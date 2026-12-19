// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/psp_sas.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
  uint8_t mem[4096];
} TestMem;

static const uint8_t* test_read(void* user, uint32_t addr, uint32_t len) {
  TestMem* tm = (TestMem*)user;
  if ((uint64_t)addr + (uint64_t)len > sizeof tm->mem) return NULL;
  return tm->mem + addr;
}

int main(void) {
  HashiPspSas sas;
  TestMem mem;
  memset(&mem, 0, sizeof mem);
  HashiPspSasBus bus = { &mem, test_read };

  /* uninitialized calls fail cleanly */
  uint32_t mask = 0;
  hashi_psp_sas_reset(&sas);
  assert(hashi_psp_sas_get_end_flag(&sas, &mask) == HASHI_PSP_SAS_ERR_NOT_INIT);

  /* init validation */
  assert(hashi_psp_sas_init(&sas, 32, 32, HASHI_PSP_SAS_OUT_STEREO, 44100) == HASHI_PSP_SAS_ERR_BAD_GRAIN);
  assert(hashi_psp_sas_init(&sas, 256, 32, HASHI_PSP_SAS_OUT_STEREO, 48000) == HASHI_PSP_SAS_ERR_BAD_RATE);
  assert(hashi_psp_sas_init(&sas, 256, 32, HASHI_PSP_SAS_OUT_STEREO, 44100) == HASHI_PSP_SAS_OK);

  /* all voices initially ended */
  assert(hashi_psp_sas_get_end_flag(&sas, &mask) == HASHI_PSP_SAS_OK);
  assert(mask == 0xffffffffu);

  /* load a 2-block SPU-ADPCM sample (1 data block + 1 end block) */
  uint8_t* vag = mem.mem + 0x100;
  vag[0] = 0x00; /* filter 0, shift 0 */
  vag[1] = 0x00; /* flags: continue */
  for (int i = 2; i < 16; i++) vag[i] = 0x33;
  vag[16] = 0x00;
  vag[17] = 0x01; /* flags: one-shot end */
  for (int i = 18; i < 32; i++) vag[i] = 0x11;

  assert(hashi_psp_sas_set_voice_adpcm(&sas, &bus, 0, 0x100, 32, 0) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_pitch(&sas, 0, 0x1000) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_volume(&sas, 0, 0x1000, 0x0800, 0x0800, 0x0800) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_simple_adsr(&sas, 0, 0x000f, 0x0000) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_key_on(&sas, 0) == HASHI_PSP_SAS_OK);

  assert(hashi_psp_sas_get_end_flag(&sas, &mask) == HASHI_PSP_SAS_OK);
  assert((mask & 1u) == 0u);

  int16_t out[256 * 2];
  assert(hashi_psp_sas_render(&sas, &bus, out) == HASHI_PSP_SAS_OK);
  int nonzero_l = 0, nonzero_r = 0;
  for (int i = 0; i < 256; i++) {
    if (out[i * 2] != 0) nonzero_l++;
    if (out[i * 2 + 1] != 0) nonzero_r++;
  }
  assert(nonzero_l > 0 && nonzero_r > 0);
  /* voice exhausted within 256 frames (only 56 ADPCM samples) */
  assert(hashi_psp_sas_get_end_flag(&sas, &mask) == HASHI_PSP_SAS_OK);
  assert((mask & 1u) == 1u);

  /* PCM voice + reverb + render_mix determinism */
  int16_t* pcm_src = (int16_t*)(mem.mem + 0x400);
  for (int i = 0; i < 64; i++) pcm_src[i] = (int16_t)((i & 1) ? 8000 : -8000);
  assert(hashi_psp_sas_rev_type(&sas, 1) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_rev_param(&sas, 1, 0x20) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_rev_von(&sas, 1, 1) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_voice_pcm(&sas, &bus, 1, 0x400, 64, 1) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_volume(&sas, 1, 0x1000, 0x1000, 0x0800, 0x0800) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_key_on(&sas, 1) == HASHI_PSP_SAS_OK);

  int16_t mixbuf[256 * 2];
  for (int i = 0; i < 512; i++) mixbuf[i] = 100;
  assert(hashi_psp_sas_render_mix(&sas, &bus, mixbuf, 0x1000, 0x1000) == HASHI_PSP_SAS_OK);
  assert(sas.stats.mixes == 2);

  /* noise voice */
  assert(hashi_psp_sas_set_noise(&sas, 2, 0x10) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_volume(&sas, 2, 0x0800, 0x0800, 0, 0) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_set_key_on(&sas, 2) == HASHI_PSP_SAS_OK);
  assert(hashi_psp_sas_render(&sas, &bus, out) == HASHI_PSP_SAS_OK);

  puts("hashi_psp_sas: PASS");
  return 0;
}
