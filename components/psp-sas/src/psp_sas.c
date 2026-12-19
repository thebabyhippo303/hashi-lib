// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Hashi PSP SAS: clean-room deterministic 32-voice software audio synthesizer.
// SPU-ADPCM decoding, linear pitch resampling (0x1000 = 1.0), SPU-style simple
// ADSR and custom height-curve envelopes, SPU LFSR noise voices, and feedback
// delay effect. Integer arithmetic only for bit-exact x86-64 / ARM64 output.
#include "hashi/psp_sas.h"
#include <string.h>

static int32_t sas_sar(int32_t x, unsigned n) {
  if (n == 0u) return x;
  if (x >= 0) return x >> n;
  return -((int32_t)((-(int64_t)x + ((int64_t)1 << n) - 1) >> n));
}

static int16_t sas_clamp16(int64_t x) {
  if (x > 32767) return 32767;
  if (x < -32768) return -32768;
  return (int16_t)x;
}

static const uint8_t* bus_ptr(const HashiPspSasBus* bus, uint32_t addr, uint32_t len) {
  if (!bus || !bus->read_ptr) return NULL;
  return bus->read_ptr(bus->user, addr, len);
}

void hashi_psp_sas_reset(HashiPspSas* s) {
  if (s) memset(s, 0, sizeof *s);
}

/* ---- SPU-ADPCM (documented SPU ADPCM 16-byte / 28-sample block format) ---- */
static const int32_t k_f0[5] = { 0, 60, 115, 98, 122 };
static const int32_t k_f1[5] = { 0, 0, -52, -55, -60 };

static void decode_block(HashiPspSas* s, HashiPspSasVoice* v, const uint8_t* p) {
  unsigned shift = p[0] & 15u, filter = (p[0] >> 4) & 15u;
  if (shift > 12u) shift = 9u;
  if (filter > 4u) {
    s->stats.undefined_adpcm_filters++;
    filter = 0u;
  }
  int32_t f0 = k_f0[filter], f1 = k_f1[filter];
  for (unsigned i = 0; i < 28u; i++) {
    unsigned nib = (i & 1u) ? (unsigned)(p[2u + i / 2u] >> 4) : (unsigned)(p[2u + i / 2u] & 15u);
    int32_t smp = (int32_t)(int16_t)(uint16_t)(nib << 12);
    smp = sas_sar(smp, shift);
    smp += sas_sar(v->s1 * f0 + v->s2 * f1 + 32, 6);
    if (smp > 32767) smp = 32767;
    else if (smp < -32768) smp = -32768;
    v->s2 = v->s1;
    v->s1 = smp;
    v->pcm[i] = (int16_t)smp;
  }
}

static int32_t pcm_next(const HashiPspSasBus* bus, HashiPspSasVoice* v) {
  uint32_t n = v->data_size / 2u;
  if (v->pcm_pos >= n) {
    if (v->loop && n) v->pcm_pos = 0;
    else { v->exhausted = 1; v->pads++; return 0; }
  }
  const uint8_t* p = bus_ptr(bus, v->data_addr + v->pcm_pos * 2u, 2u);
  if (!p) { v->exhausted = 1; v->pads++; return 0; }
  v->pcm_pos++;
  return (int16_t)(uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int32_t vag_next(HashiPspSas* s, const HashiPspSasBus* bus, HashiPspSasVoice* v) {
  if (v->exhausted) { v->pads++; return 0; }
  if (v->kind) return pcm_next(bus, v);
  if (v->pcm_idx >= 28u) {
    int end = (v->blk_flags & 1u) || v->blk_off >= v->data_size;
    if (end) {
      if (v->loop && (v->blk_flags & 3u) != 1u) {
        v->blk_off = v->loop_off;
        v->blk_flags = 0;
      } else {
        v->exhausted = 1;
        v->pads++;
        return 0;
      }
    }
    const uint8_t* p = bus_ptr(bus, v->data_addr + v->blk_off, 16u);
    if (!p || v->blk_off + 16u > v->data_size || p[1] == 7u) {
      v->exhausted = 1;
      v->pads++;
      return 0;
    }
    decode_block(s, v, p);
    v->blk_flags = p[1] > 7u ? 0u : p[1];
    if (v->blk_flags & 4u) v->loop_off = v->blk_off;
    v->blk_off += 16u;
    v->pcm_idx = 0;
  }
  return v->pcm[v->pcm_idx++];
}

/* ---- SPU LFSR noise generator ---- */
static int32_t noise_next(HashiPspSasVoice* v) {
  uint32_t thr = 0x20000u >> ((v->noise_freq >> 2) & 15u);
  v->noise_acc += 4u + (v->noise_freq & 3u);
  if (v->noise_acc >= thr) {
    v->noise_acc -= thr;
    uint32_t l = v->lfsr;
    uint32_t parity = ((l >> 15) ^ (l >> 12) ^ (l >> 11) ^ (l >> 10) ^ 1u) & 1u;
    v->lfsr = ((l << 1) | parity) & 0xffffu;
  }
  return (int16_t)(uint16_t)v->lfsr;
}

/* ---- envelopes ---- */
static int32_t cstep_up(uint32_t curve, uint32_t rate, int32_t h) {
  int64_t st = rate;
  if (curve == HASHI_PSP_SAS_CURVE_EXP_UP) {
    st = ((int64_t)(HASHI_PSP_SAS_ENV_MAX - h) * (int64_t)rate) >> 30;
    if (st < 1) st = 1;
  } else if (curve == HASHI_PSP_SAS_CURVE_BENT && h >= (int32_t)(((int64_t)HASHI_PSP_SAS_ENV_MAX * 3) / 4)) {
    st = (int64_t)rate / 4;
    if (st < 1) st = 1;
  }
  return st > HASHI_PSP_SAS_ENV_MAX ? HASHI_PSP_SAS_ENV_MAX : (int32_t)st;
}

static int32_t cstep_down(uint32_t curve, uint32_t rate, int32_t h) {
  int64_t st = rate;
  if (curve == HASHI_PSP_SAS_CURVE_EXP_DOWN) {
    st = ((int64_t)h * (int64_t)rate) >> 30;
    if (st < 1) st = 1;
  }
  return st > HASHI_PSP_SAS_ENV_MAX ? HASHI_PSP_SAS_ENV_MAX : (int32_t)st;
}

static int curve_is_down(uint32_t cu) {
  return cu == HASHI_PSP_SAS_CURVE_LIN_DOWN || cu == HASHI_PSP_SAS_CURVE_EXP_DOWN;
}

static void env_step_custom(HashiPspSasVoice* v) {
  int32_t h = v->h30;
  const int32_t sl = (int32_t)v->sl;
  switch (v->phase) {
    case HASHI_PSP_SAS_ATTACK:
      if (v->cc[0] == HASHI_PSP_SAS_CURVE_DIRECT) h = HASHI_PSP_SAS_ENV_MAX;
      else h += cstep_up(curve_is_down(v->cc[0]) ? HASHI_PSP_SAS_CURVE_LIN_UP : v->cc[0], v->cr[0], h);
      if (h >= HASHI_PSP_SAS_ENV_MAX) { h = HASHI_PSP_SAS_ENV_MAX; v->phase = HASHI_PSP_SAS_DECAY; }
      break;
    case HASHI_PSP_SAS_DECAY:
      if (v->cc[1] == HASHI_PSP_SAS_CURVE_DIRECT) h = sl;
      else h -= cstep_down(v->cc[1], v->cr[1], h);
      if (h <= sl) { h = sl; v->phase = HASHI_PSP_SAS_SUSTAIN; }
      break;
    case HASHI_PSP_SAS_SUSTAIN:
      if (v->cc[2] == HASHI_PSP_SAS_CURVE_DIRECT) break;
      if (curve_is_down(v->cc[2])) {
        h -= cstep_down(v->cc[2], v->cr[2], h);
        if (h < 0) h = 0;
      } else {
        h += cstep_up(v->cc[2], v->cr[2], h);
        if (h > HASHI_PSP_SAS_ENV_MAX) h = HASHI_PSP_SAS_ENV_MAX;
      }
      break;
    default:
      if (v->cc[3] == HASHI_PSP_SAS_CURVE_DIRECT) h = 0;
      else h -= cstep_down(v->cc[3] == HASHI_PSP_SAS_CURVE_EXP_DOWN ? HASHI_PSP_SAS_CURVE_EXP_DOWN
                                                                     : HASHI_PSP_SAS_CURVE_LIN_DOWN,
                           v->cr[3], h);
      if (h <= 0) { h = 0; v->on = 0; }
      break;
  }
  v->h30 = h;
  v->level = h >> 15;
}

static void env_step(HashiPspSasVoice* v) {
  if (v->custom) { env_step_custom(v); return; }
  if (v->counter > 1u) { v->counter--; return; }
  uint32_t shift;
  int32_t base;
  int expo, dec;
  switch (v->phase) {
    case HASHI_PSP_SAS_ATTACK:
      shift = (v->adsr1 >> 10) & 31u;
      base = 7 - (int32_t)((v->adsr1 >> 8) & 3u);
      expo = (int)((v->adsr1 >> 15) & 1u);
      dec = 0;
      break;
    case HASHI_PSP_SAS_DECAY:
      shift = (v->adsr1 >> 4) & 15u;
      base = -8;
      expo = 1;
      dec = 1;
      break;
    case HASHI_PSP_SAS_SUSTAIN:
      shift = (v->adsr2 >> 8) & 31u;
      dec = (int)((v->adsr2 >> 14) & 1u);
      base = dec ? -8 + (int32_t)((v->adsr2 >> 6) & 3u) : 7 - (int32_t)((v->adsr2 >> 6) & 3u);
      expo = (int)((v->adsr2 >> 15) & 1u);
      break;
    default:
      shift = v->adsr2 & 31u;
      base = -8;
      expo = (int)((v->adsr2 >> 5) & 1u);
      dec = 1;
      break;
  }
  int32_t cycles = 1 << (shift > 11u ? shift - 11u : 0u);
  int32_t step = base * (1 << (shift < 11u ? 11u - shift : 0u));
  if (expo && dec) step = -(((-step) * v->level + 0x7fff) >> 15);
  if (expo && !dec && v->level > 0x6000) cycles *= 4;
  v->counter = (uint32_t)cycles;
  int32_t lv = v->level + step;
  v->level = lv < 0 ? 0 : (lv > 0x7fff ? 0x7fff : lv);
  if (v->phase == HASHI_PSP_SAS_ATTACK && v->level >= 0x7fff) {
    v->phase = HASHI_PSP_SAS_DECAY;
    v->counter = 0;
  } else if (v->phase == HASHI_PSP_SAS_DECAY &&
             v->level <= (int32_t)(((v->adsr1 & 15u) + 1u) * 0x800u)) {
    v->phase = HASHI_PSP_SAS_SUSTAIN;
    v->counter = 0;
  } else if (v->phase == HASHI_PSP_SAS_RELEASE && v->level == 0) {
    v->on = 0;
  }
}

static void to_custom(HashiPspSasVoice* v) {
  if (!v->custom) { v->custom = 1; v->h30 = v->level << 15; }
}

static void to_simple(HashiPspSasVoice* v) {
  if (v->custom) { v->custom = 0; v->level = v->h30 >> 15; v->counter = 0; }
}

static void key_on_voice(HashiPspSasVoice* v) {
  v->on = 1; v->ended = 0; v->phase = HASHI_PSP_SAS_ATTACK;
  v->level = 0; v->h30 = 0; v->counter = 0; v->primed = 0; v->pcm_pos = 0;
  v->blk_off = 0; v->loop_off = 0; v->blk_flags = 0; v->s1 = v->s2 = 0;
  v->pcm_idx = 28; v->exhausted = 0; v->pads = 0;
  v->cur = v->next = 0; v->frac = 0; v->lfsr = 0; v->noise_acc = 0;
}

static uint32_t height_of(const HashiPspSasVoice* v) {
  return v->custom ? (uint32_t)v->h30 : ((uint32_t)v->level << 15);
}

static int rev_active(const HashiPspSas* s) {
  return s->rev_type != 0u && s->rev_wet != 0u;
}

static void sas_mix(HashiPspSas* s, const HashiPspSasBus* bus,
                    int32_t* mixl, int32_t* mixr, uint32_t grain) {
  int32_t effl[HASHI_PSP_SAS_MAX_GRAIN], effr[HASHI_PSP_SAS_MAX_GRAIN];
  const int wet = rev_active(s);
  uint32_t playing = 0;
  if (wet) {
    memset(effl, 0, grain * sizeof(int32_t));
    memset(effr, 0, grain * sizeof(int32_t));
  }
  for (uint32_t vi = 0; vi < s->nvoices; vi++) {
    HashiPspSasVoice* v = &s->v[vi];
    if (!v->on || v->paused) continue;
    playing++;
    s->stats.voice_grains++;
    if (!v->noise && !v->primed) {
      v->cur = vag_next(s, bus, v);
      v->next = vag_next(s, bus, v);
      v->frac = 0;
      v->primed = 1;
    }
    for (uint32_t i = 0; i < grain; i++) {
      int32_t smp = v->noise ? noise_next(v)
                             : (v->cur + sas_sar((v->next - v->cur) * (int32_t)v->frac, 12));
      env_step(v);
      if (!v->on) break;
      int32_t e = (smp * v->level) / 0x7fff;
      if (s->rev_dry) {
        mixl[i] += (e * v->vol[0]) / 0x1000;
        mixr[i] += (e * v->vol[1]) / 0x1000;
      }
      if (wet) {
        effl[i] += (e * v->vol[2]) / 0x1000;
        effr[i] += (e * v->vol[3]) / 0x1000;
      }
      if (!v->noise) {
        v->frac += v->pitch;
        while (v->frac >= 0x1000u) {
          v->frac -= 0x1000u;
          v->cur = v->next;
          v->next = vag_next(s, bus, v);
        }
        if (v->exhausted && v->pads >= 2u) {
          v->on = 0;
          v->ended = 1;
          break;
        }
      }
    }
  }
  s->stats.mixes++;
  if (playing > s->stats.peak_voices) s->stats.peak_voices = playing;
  if (wet) {
    const uint32_t delay_frames = (s->rev_delay + 1u) * 0x40u;
    for (uint32_t i = 0; i < grain; i++) {
      uint32_t rd = (s->rev_pos + HASHI_PSP_SAS_REV_LEN - delay_frames) % HASHI_PSP_SAS_REV_LEN;
      int32_t yl = s->rev_buf[0][rd], yr = s->rev_buf[1][rd];
      s->rev_buf[0][s->rev_pos] = sas_clamp16((int64_t)effl[i] + (yl * (int32_t)s->rev_fb) / 0x80);
      s->rev_buf[1][s->rev_pos] = sas_clamp16((int64_t)effr[i] + (yr * (int32_t)s->rev_fb) / 0x80);
      s->rev_pos = (s->rev_pos + 1u) % HASHI_PSP_SAS_REV_LEN;
      mixl[i] += (yl * s->rev_vol_l) / 0x1000;
      mixr[i] += (yr * s->rev_vol_r) / 0x1000;
    }
    s->rev_dirty = 1;
  }
}

/* ---- public API ---- */
static HashiPspSasResult check_ready(const HashiPspSas* s) {
  if (!s) return HASHI_PSP_SAS_ERR_BAD_ARG;
  if (!s->inited) return HASHI_PSP_SAS_ERR_NOT_INIT;
  return HASHI_PSP_SAS_OK;
}

static HashiPspSasResult check_voice(const HashiPspSas* s, uint32_t voice) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (voice >= s->nvoices) return HASHI_PSP_SAS_ERR_BAD_VOICE;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_init(HashiPspSas* s, uint32_t grain, uint32_t max_voices,
                                     uint32_t output_mode, uint32_t sample_rate) {
  if (!s) return HASHI_PSP_SAS_ERR_BAD_ARG;
  if (grain < HASHI_PSP_SAS_MIN_GRAIN || grain > HASHI_PSP_SAS_MAX_GRAIN || (grain & 0x1fu))
    return HASHI_PSP_SAS_ERR_BAD_GRAIN;
  if (max_voices < 1u || max_voices > HASHI_PSP_SAS_MAX_VOICES)
    return HASHI_PSP_SAS_ERR_BAD_VOICES;
  if (output_mode > HASHI_PSP_SAS_OUT_MONO)
    return HASHI_PSP_SAS_ERR_BAD_OUTMODE;
  if (sample_rate != 44100u)
    return HASHI_PSP_SAS_ERR_BAD_RATE;

  hashi_psp_sas_reset(s);
  s->inited = 1;
  s->grain = grain;
  s->nvoices = max_voices;
  s->outmode = output_mode;
  s->rate = sample_rate;
  for (uint32_t i = 0; i < HASHI_PSP_SAS_MAX_VOICES; i++) {
    HashiPspSasVoice* v = &s->v[i];
    v->pitch = 0x1000u;
    v->adsr1 = 0x000fu;
    v->adsr2 = 0u;
    v->pcm_idx = 28u;
    v->cr[0] = v->cr[1] = v->cr[3] = 0x7fffffffu;
    v->cr[2] = 0u;
    v->cc[0] = HASHI_PSP_SAS_CURVE_LIN_UP;
    v->cc[1] = HASHI_PSP_SAS_CURVE_LIN_DOWN;
    v->cc[2] = HASHI_PSP_SAS_CURVE_DIRECT;
    v->cc[3] = HASHI_PSP_SAS_CURVE_LIN_DOWN;
    v->sl = HASHI_PSP_SAS_ENV_MAX;
  }
  s->rev_dry = 1u;
  s->rev_wet = 0u;
  s->rev_delay = 0x10u;
  s->rev_fb = 0x40u;
  s->rev_vol_l = s->rev_vol_r = 0x1000;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_voice_adpcm(HashiPspSas* s, const HashiPspSasBus* bus,
                                                uint32_t voice, uint32_t addr, uint32_t size,
                                                uint32_t loop) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (size == 0u || (size & 15u) || size >= 0x100000u) return HASHI_PSP_SAS_ERR_BAD_ADPCM;
  if (loop > 1u) return HASHI_PSP_SAS_ERR_BAD_LOOP;
  if (!bus_ptr(bus, addr, size)) return HASHI_PSP_SAS_ERR_MEMORY_FAULT;

  HashiPspSasVoice* v = &s->v[voice];
  uint32_t on = v->on, paused = v->paused;
  v->data_addr = addr; v->data_size = size; v->loop = loop; v->noise = 0; v->kind = 0;
  key_on_voice(v);
  v->on = on; v->paused = paused; v->ended = 0;
  if (!on) v->level = 0;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_voice_pcm(HashiPspSas* s, const HashiPspSasBus* bus,
                                              uint32_t voice, uint32_t addr, uint32_t sample_count,
                                              uint32_t loop) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (sample_count == 0u || sample_count > 0x10000u || (addr & 1u)) return HASHI_PSP_SAS_ERR_BAD_PCM;
  if (loop > 1u) return HASHI_PSP_SAS_ERR_BAD_LOOP;
  if (!bus_ptr(bus, addr, sample_count * 2u)) return HASHI_PSP_SAS_ERR_MEMORY_FAULT;

  HashiPspSasVoice* v = &s->v[voice];
  uint32_t on = v->on, paused = v->paused;
  v->data_addr = addr; v->data_size = sample_count * 2u; v->loop = loop; v->noise = 0; v->kind = 1;
  key_on_voice(v);
  v->on = on; v->paused = paused; v->ended = 0;
  if (!on) { v->level = 0; v->h30 = 0; }
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_noise(HashiPspSas* s, uint32_t voice, uint32_t freq) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (freq > 0x3fu) return HASHI_PSP_SAS_ERR_BAD_NOISE;
  s->v[voice].noise = 1u;
  s->v[voice].noise_freq = freq;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_pitch(HashiPspSas* s, uint32_t voice, uint32_t pitch) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (pitch < 1u || pitch > 0x4000u) return HASHI_PSP_SAS_ERR_BAD_PITCH;
  s->v[voice].pitch = pitch;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_volume(HashiPspSas* s, uint32_t voice,
                                           int32_t left, int32_t right,
                                           int32_t effect_left, int32_t effect_right) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  int32_t vol[4] = { left, right, effect_left, effect_right };
  for (int i = 0; i < 4; i++) {
    if (vol[i] < -0x1000 || vol[i] > 0x1000) return HASHI_PSP_SAS_ERR_BAD_VOLUME;
  }
  for (int i = 0; i < 4; i++) s->v[voice].vol[i] = vol[i];
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_simple_adsr(HashiPspSas* s, uint32_t voice,
                                                uint32_t adsr1, uint32_t adsr2) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  to_simple(&s->v[voice]);
  s->v[voice].adsr1 = adsr1 & 0xffffu;
  s->v[voice].adsr2 = adsr2 & 0xffffu;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_adsr(HashiPspSas* s, uint32_t voice, uint32_t flags,
                                         uint32_t attack, uint32_t decay,
                                         uint32_t sustain, uint32_t release) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  uint32_t rates[4] = { attack, decay, sustain, release };
  if (flags > 15u) return HASHI_PSP_SAS_ERR_BAD_ADSR;
  for (int i = 0; i < 4; i++) {
    if (((flags >> i) & 1u) && rates[i] > 0x7fffffffu) return HASHI_PSP_SAS_ERR_BAD_ADSR;
  }
  to_custom(&s->v[voice]);
  for (int i = 0; i < 4; i++) {
    if ((flags >> i) & 1u) s->v[voice].cr[i] = rates[i];
  }
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_adsr_mode(HashiPspSas* s, uint32_t voice, uint32_t flags,
                                              uint32_t attack_curve, uint32_t decay_curve,
                                              uint32_t sustain_curve, uint32_t release_curve) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  uint32_t modes[4] = { attack_curve, decay_curve, sustain_curve, release_curve };
  if (flags > 15u) return HASHI_PSP_SAS_ERR_BAD_ADSR;
  for (int i = 0; i < 4; i++) {
    if (((flags >> i) & 1u) && modes[i] > HASHI_PSP_SAS_CURVE_DIRECT) return HASHI_PSP_SAS_ERR_BAD_ADSR;
  }
  to_custom(&s->v[voice]);
  for (int i = 0; i < 4; i++) {
    if ((flags >> i) & 1u) s->v[voice].cc[i] = modes[i];
  }
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_sl(HashiPspSas* s, uint32_t voice, uint32_t sustain_level) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (sustain_level > 0x40000000u) return HASHI_PSP_SAS_ERR_BAD_ADSR;
  to_custom(&s->v[voice]);
  s->v[voice].sl = sustain_level > (uint32_t)HASHI_PSP_SAS_ENV_MAX
                       ? (uint32_t)HASHI_PSP_SAS_ENV_MAX
                       : sustain_level;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_key_on(HashiPspSas* s, uint32_t voice) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  uint32_t paused = s->v[voice].paused;
  key_on_voice(&s->v[voice]);
  s->v[voice].paused = paused;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_key_off(HashiPspSas* s, uint32_t voice) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (s->v[voice].on) {
    s->v[voice].phase = HASHI_PSP_SAS_RELEASE;
    s->v[voice].counter = 0;
  }
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_pause(HashiPspSas* s, uint32_t voice_bits, int pause) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  uint32_t p = pause ? 1u : 0u;
  for (uint32_t i = 0; i < s->nvoices; i++) {
    if ((voice_bits >> i) & 1u) s->v[i].paused = p;
  }
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_get_pause_flag(const HashiPspSas* s, uint32_t* out_mask) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (!out_mask) return HASHI_PSP_SAS_ERR_BAD_ARG;
  uint32_t m = 0;
  for (uint32_t i = 0; i < s->nvoices; i++) if (s->v[i].paused) m |= 1u << i;
  *out_mask = m;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_get_end_flag(const HashiPspSas* s, uint32_t* out_mask) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (!out_mask) return HASHI_PSP_SAS_ERR_BAD_ARG;
  uint32_t m = 0;
  for (uint32_t i = 0; i < s->nvoices; i++) if (!s->v[i].on) m |= 1u << i;
  *out_mask = m;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_get_envelope_height(const HashiPspSas* s, uint32_t voice,
                                                    uint32_t* out_height) {
  HashiPspSasResult r = check_voice(s, voice);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (!out_height) return HASHI_PSP_SAS_ERR_BAD_ARG;
  *out_height = s->v[voice].on ? height_of(&s->v[voice]) : 0u;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_get_all_envelope_heights(const HashiPspSas* s,
                                                         uint32_t out_heights[HASHI_PSP_SAS_MAX_VOICES]) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (!out_heights) return HASHI_PSP_SAS_ERR_BAD_ARG;
  for (uint32_t i = 0; i < HASHI_PSP_SAS_MAX_VOICES; i++) {
    out_heights[i] = (i < s->nvoices && s->v[i].on) ? height_of(&s->v[i]) : 0u;
  }
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_get_grain(const HashiPspSas* s, uint32_t* out_grain) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (!out_grain) return HASHI_PSP_SAS_ERR_BAD_ARG;
  *out_grain = s->grain;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_grain(HashiPspSas* s, uint32_t grain) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (grain < HASHI_PSP_SAS_MIN_GRAIN || grain > HASHI_PSP_SAS_MAX_GRAIN || (grain & 0x1fu))
    return HASHI_PSP_SAS_ERR_BAD_GRAIN;
  s->grain = grain;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_get_output_mode(const HashiPspSas* s, uint32_t* out_mode) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (!out_mode) return HASHI_PSP_SAS_ERR_BAD_ARG;
  *out_mode = s->outmode;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_set_output_mode(HashiPspSas* s, uint32_t mode) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (mode > HASHI_PSP_SAS_OUT_MONO) return HASHI_PSP_SAS_ERR_BAD_OUTMODE;
  s->outmode = mode;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_rev_type(HashiPspSas* s, uint32_t type) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (type > 9u) return HASHI_PSP_SAS_ERR_BAD_EFFECT;
  s->rev_type = type;
  memset(s->rev_buf, 0, sizeof s->rev_buf);
  s->rev_pos = 0;
  s->rev_dirty = 0;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_rev_param(HashiPspSas* s, uint32_t delay, uint32_t feedback) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (delay > 0x7fu || feedback > 0x7fu) return HASHI_PSP_SAS_ERR_BAD_EFFECT;
  s->rev_delay = delay;
  s->rev_fb = feedback;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_rev_evol(HashiPspSas* s, int32_t left, int32_t right) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (left < -0x1000 || left > 0x1000 || right < -0x1000 || right > 0x1000)
    return HASHI_PSP_SAS_ERR_BAD_VOLUME;
  s->rev_vol_l = left;
  s->rev_vol_r = right;
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_rev_von(HashiPspSas* s, uint32_t dry, uint32_t wet) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (dry > 1u || wet > 1u) return HASHI_PSP_SAS_ERR_BAD_EFFECT;
  s->rev_dry = dry;
  s->rev_wet = wet;
  return HASHI_PSP_SAS_OK;
}

static HashiPspSasResult render_impl(HashiPspSas* s, const HashiPspSasBus* bus,
                                     int16_t* pcm_io, int use_input,
                                     int32_t left_vol, int32_t right_vol) {
  HashiPspSasResult r = check_ready(s);
  if (r != HASHI_PSP_SAS_OK) return r;
  if (!pcm_io) return HASHI_PSP_SAS_ERR_BAD_ARG;
  if (left_vol < -0x1000 || left_vol > 0x1000 || right_vol < -0x1000 || right_vol > 0x1000)
    return HASHI_PSP_SAS_ERR_BAD_VOLUME;

  const uint32_t g = s->grain;
  int32_t ml[HASHI_PSP_SAS_MAX_GRAIN], mr[HASHI_PSP_SAS_MAX_GRAIN];
  memset(ml, 0, g * sizeof(int32_t));
  memset(mr, 0, g * sizeof(int32_t));
  sas_mix(s, bus, ml, mr, g);

  if (s->outmode == HASHI_PSP_SAS_OUT_STEREO) {
    for (uint32_t i = 0; i < g; i++) {
      int32_t il = use_input ? (int32_t)pcm_io[i * 2u] : 0;
      int32_t ir = use_input ? (int32_t)pcm_io[i * 2u + 1u] : 0;
      int64_t pl = ((int64_t)ml[i] * left_vol) / 0x1000;
      int64_t pr = ((int64_t)mr[i] * right_vol) / 0x1000;
      pcm_io[i * 2u]      = sas_clamp16(il + pl);
      pcm_io[i * 2u + 1u] = sas_clamp16(ir + pr);
    }
  } else {
    for (uint32_t i = 0; i < g; i++) {
      int32_t in = use_input ? (int32_t)pcm_io[i] : 0;
      int64_t p = (((int64_t)ml[i] * left_vol) / 0x1000 + ((int64_t)mr[i] * right_vol) / 0x1000) / 2;
      pcm_io[i] = sas_clamp16(in + p);
    }
  }
  return HASHI_PSP_SAS_OK;
}

HashiPspSasResult hashi_psp_sas_render(HashiPspSas* s, const HashiPspSasBus* bus,
                                       int16_t* pcm_out) {
  return render_impl(s, bus, pcm_out, 0, 0x1000, 0x1000);
}

HashiPspSasResult hashi_psp_sas_render_mix(HashiPspSas* s, const HashiPspSasBus* bus,
                                           int16_t* pcm_inout, int32_t left_vol, int32_t right_vol) {
  return render_impl(s, bus, pcm_inout, 1, left_vol, right_vol);
}
