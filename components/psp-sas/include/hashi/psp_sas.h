// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Hashi PSP SAS: clean-room deterministic 32-voice software audio synthesizer.
// Supports SPU-ADPCM ("VAG") decoding, 16-bit signed mono PCM voices, SPU LFSR
// noise voices, linear pitch resampling (0x1000 = 1.0, 0x4000 = 4.0), SPU-style
// simple ADSR and custom height-curve envelopes, per-voice dry/effect stereo
// volumes (-0x1000..0x1000), and a deterministic feedback delay effect unit.
//
// Integer arithmetic only; arithmetic right shifts use explicit floor division
// semantics so x86-64 and ARM64 builds produce bit-identical PCM output.
#ifndef HASHI_PSP_SAS_H
#define HASHI_PSP_SAS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
  HASHI_PSP_SAS_MAX_VOICES = 32,
  HASHI_PSP_SAS_MIN_GRAIN  = 0x40,
  HASHI_PSP_SAS_MAX_GRAIN  = 0x800,
  HASHI_PSP_SAS_ENV_MAX    = 0x3fff8000,
  HASHI_PSP_SAS_REV_LEN    = 0x2000
};

typedef enum HashiPspSasResult {
  HASHI_PSP_SAS_OK                = 0,
  HASHI_PSP_SAS_ERR_NOT_INIT      = -1,
  HASHI_PSP_SAS_ERR_BAD_ARG       = -2,
  HASHI_PSP_SAS_ERR_BAD_GRAIN     = -3,
  HASHI_PSP_SAS_ERR_BAD_VOICES    = -4,
  HASHI_PSP_SAS_ERR_BAD_OUTMODE   = -5,
  HASHI_PSP_SAS_ERR_BAD_RATE      = -6,
  HASHI_PSP_SAS_ERR_BAD_VOICE     = -7,
  HASHI_PSP_SAS_ERR_BAD_PITCH     = -8,
  HASHI_PSP_SAS_ERR_BAD_ADPCM     = -9,
  HASHI_PSP_SAS_ERR_BAD_PCM       = -10,
  HASHI_PSP_SAS_ERR_BAD_LOOP      = -11,
  HASHI_PSP_SAS_ERR_BAD_NOISE     = -12,
  HASHI_PSP_SAS_ERR_BAD_VOLUME    = -13,
  HASHI_PSP_SAS_ERR_BAD_ADSR      = -14,
  HASHI_PSP_SAS_ERR_BAD_EFFECT    = -15,
  HASHI_PSP_SAS_ERR_MEMORY_FAULT  = -16
} HashiPspSasResult;

typedef enum HashiPspSasOutMode {
  HASHI_PSP_SAS_OUT_STEREO = 0,
  HASHI_PSP_SAS_OUT_MONO   = 1
} HashiPspSasOutMode;

typedef enum HashiPspSasPhase {
  HASHI_PSP_SAS_ATTACK  = 0,
  HASHI_PSP_SAS_DECAY   = 1,
  HASHI_PSP_SAS_SUSTAIN = 2,
  HASHI_PSP_SAS_RELEASE = 3
} HashiPspSasPhase;

typedef enum HashiPspSasCurve {
  HASHI_PSP_SAS_CURVE_LIN_UP   = 0,
  HASHI_PSP_SAS_CURVE_LIN_DOWN = 1,
  HASHI_PSP_SAS_CURVE_BENT     = 2,
  HASHI_PSP_SAS_CURVE_EXP_DOWN = 3,
  HASHI_PSP_SAS_CURVE_EXP_UP   = 4,
  HASHI_PSP_SAS_CURVE_DIRECT   = 5
} HashiPspSasCurve;

/* Guest memory read interface supplied by the caller.
 * Must return a pointer to `len` readable bytes at `addr`, or NULL on fault. */
typedef struct HashiPspSasBus {
  void* user;
  const uint8_t* (*read_ptr)(void* user, uint32_t addr, uint32_t len);
} HashiPspSasBus;

typedef struct HashiPspSasVoice {
  uint32_t on, paused, ended, noise, loop, phase, primed;
  uint32_t data_addr, data_size, blk_off, loop_off, blk_flags;
  int32_t  s1, s2;
  int16_t  pcm[28];
  uint32_t pcm_idx;
  uint32_t exhausted, pads;
  int32_t  cur, next;
  uint32_t frac;
  uint32_t pitch;
  int32_t  vol[4]; /* dry L, dry R, effect L, effect R (-0x1000..0x1000) */
  uint32_t adsr1, adsr2;
  int32_t  level;
  uint32_t counter;
  uint32_t lfsr, noise_acc, noise_freq;
  uint32_t kind;    /* 0 = SPU-ADPCM, 1 = signed 16-bit mono PCM */
  uint32_t pcm_pos;
  uint32_t custom;  /* 0 = simple SPU ADSR, 1 = custom curve/rate height model */
  uint32_t cr[4], cc[4];
  uint32_t sl;
  int32_t  h30;
} HashiPspSasVoice;

typedef struct HashiPspSasStats {
  uint64_t mixes;
  uint64_t voice_grains;
  uint32_t peak_voices;
  uint64_t undefined_adpcm_filters;
} HashiPspSasStats;

typedef struct HashiPspSas {
  uint32_t inited, grain, nvoices, outmode, rate;
  HashiPspSasVoice v[HASHI_PSP_SAS_MAX_VOICES];
  uint32_t rev_type, rev_delay, rev_fb, rev_dry, rev_wet, rev_pos, rev_dirty;
  int32_t  rev_vol_l, rev_vol_r;
  int16_t  rev_buf[2][HASHI_PSP_SAS_REV_LEN];
  HashiPspSasStats stats;
} HashiPspSas;

void hashi_psp_sas_reset(HashiPspSas* s);
HashiPspSasResult hashi_psp_sas_init(HashiPspSas* s, uint32_t grain, uint32_t max_voices,
                                     uint32_t output_mode, uint32_t sample_rate);

HashiPspSasResult hashi_psp_sas_set_voice_adpcm(HashiPspSas* s, const HashiPspSasBus* bus,
                                                uint32_t voice, uint32_t addr, uint32_t size,
                                                uint32_t loop);
HashiPspSasResult hashi_psp_sas_set_voice_pcm(HashiPspSas* s, const HashiPspSasBus* bus,
                                              uint32_t voice, uint32_t addr, uint32_t sample_count,
                                              uint32_t loop);
HashiPspSasResult hashi_psp_sas_set_noise(HashiPspSas* s, uint32_t voice, uint32_t freq);
HashiPspSasResult hashi_psp_sas_set_pitch(HashiPspSas* s, uint32_t voice, uint32_t pitch);
HashiPspSasResult hashi_psp_sas_set_volume(HashiPspSas* s, uint32_t voice,
                                           int32_t left, int32_t right,
                                           int32_t effect_left, int32_t effect_right);
HashiPspSasResult hashi_psp_sas_set_simple_adsr(HashiPspSas* s, uint32_t voice,
                                                uint32_t adsr1, uint32_t adsr2);
HashiPspSasResult hashi_psp_sas_set_adsr(HashiPspSas* s, uint32_t voice, uint32_t flags,
                                         uint32_t attack, uint32_t decay,
                                         uint32_t sustain, uint32_t release);
HashiPspSasResult hashi_psp_sas_set_adsr_mode(HashiPspSas* s, uint32_t voice, uint32_t flags,
                                              uint32_t attack_curve, uint32_t decay_curve,
                                              uint32_t sustain_curve, uint32_t release_curve);
HashiPspSasResult hashi_psp_sas_set_sl(HashiPspSas* s, uint32_t voice, uint32_t sustain_level);
HashiPspSasResult hashi_psp_sas_set_key_on(HashiPspSas* s, uint32_t voice);
HashiPspSasResult hashi_psp_sas_set_key_off(HashiPspSas* s, uint32_t voice);
HashiPspSasResult hashi_psp_sas_set_pause(HashiPspSas* s, uint32_t voice_bits, int pause);

HashiPspSasResult hashi_psp_sas_get_pause_flag(const HashiPspSas* s, uint32_t* out_mask);
HashiPspSasResult hashi_psp_sas_get_end_flag(const HashiPspSas* s, uint32_t* out_mask);
HashiPspSasResult hashi_psp_sas_get_envelope_height(const HashiPspSas* s, uint32_t voice,
                                                    uint32_t* out_height);
HashiPspSasResult hashi_psp_sas_get_all_envelope_heights(const HashiPspSas* s,
                                                         uint32_t out_heights[HASHI_PSP_SAS_MAX_VOICES]);

HashiPspSasResult hashi_psp_sas_get_grain(const HashiPspSas* s, uint32_t* out_grain);
HashiPspSasResult hashi_psp_sas_set_grain(HashiPspSas* s, uint32_t grain);
HashiPspSasResult hashi_psp_sas_get_output_mode(const HashiPspSas* s, uint32_t* out_mode);
HashiPspSasResult hashi_psp_sas_set_output_mode(HashiPspSas* s, uint32_t mode);

HashiPspSasResult hashi_psp_sas_rev_type(HashiPspSas* s, uint32_t type);
HashiPspSasResult hashi_psp_sas_rev_param(HashiPspSas* s, uint32_t delay, uint32_t feedback);
HashiPspSasResult hashi_psp_sas_rev_evol(HashiPspSas* s, int32_t left, int32_t right);
HashiPspSasResult hashi_psp_sas_rev_von(HashiPspSas* s, uint32_t dry, uint32_t wet);

/* Render one grain into `pcm_out`.
 * Stereo mode expects `grain * 2` int16 samples (interleaved L, R).
 * Mono mode expects `grain` int16 samples. */
HashiPspSasResult hashi_psp_sas_render(HashiPspSas* s, const HashiPspSasBus* bus,
                                       int16_t* pcm_out);
HashiPspSasResult hashi_psp_sas_render_mix(HashiPspSas* s, const HashiPspSasBus* bus,
                                           int16_t* pcm_inout, int32_t left_vol, int32_t right_vol);

#ifdef __cplusplus
}
#endif

#endif /* HASHI_PSP_SAS_H */
