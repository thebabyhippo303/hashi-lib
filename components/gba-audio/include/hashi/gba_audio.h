// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Native GBA sound generation inside Hashi GBA audio. Separate from the GameCube
// DSP microcode family; no emulator or game-core types cross this API.
typedef struct hashi_gba_audio_context hashi_gba_audio_context;
// Callbacks are synchronous; they must not reenter or destroy this context.
typedef struct hashi_gba_audio_config {
  void* user;
  void (*samples)(void*, const int16_t* stereo_lr, size_t frames, unsigned rate);
  void (*request_dma)(void*, unsigned channel, uint64_t cycle);
} hashi_gba_audio_config;
typedef enum hashi_gba_audio_result {
  HASHI_GBA_AUDIO_OK, HASHI_GBA_AUDIO_BAD_ARGUMENT, HASHI_GBA_AUDIO_TIME_REVERSED, HASHI_GBA_AUDIO_UNSUPPORTED
} hashi_gba_audio_result;
hashi_gba_audio_context* hashi_gba_audio_create(const hashi_gba_audio_config*);
void hashi_gba_audio_destroy(hashi_gba_audio_context*);
// Register offsets are relative to0x04000000: PSG60..80,mixer82..88,wave90..9E.
// Includes native square/wave/noise channels; hardware-edge qualification remains
// separate from implementation and the documented register contracts.
hashi_gba_audio_result hashi_gba_audio_read16(hashi_gba_audio_context*, uint64_t cycle, unsigned offset, uint16_t* value);
hashi_gba_audio_result hashi_gba_audio_write_masked(hashi_gba_audio_context*, uint64_t cycle, unsigned offset, uint16_t value, uint16_t mask);
hashi_gba_audio_result hashi_gba_audio_write16(hashi_gba_audio_context*, uint64_t cycle, unsigned offset, uint16_t value);
hashi_gba_audio_result hashi_gba_audio_push(hashi_gba_audio_context*, uint64_t cycle, unsigned channel, uint32_t little_endian_samples, unsigned bytes);
// Host timer-overflow event; no timer/CPU simulation is hidden in audio.
hashi_gba_audio_result hashi_gba_audio_timer(hashi_gba_audio_context*, uint64_t cycle, unsigned timer);
hashi_gba_audio_result hashi_gba_audio_advance(hashi_gba_audio_context*, uint64_t cycle);
// Pointer-free, little-endian state. Save/load never serializes callbacks.
size_t hashi_gba_audio_state_size(void);
size_t hashi_gba_audio_save(const hashi_gba_audio_context*, void* data, size_t capacity);
int hashi_gba_audio_load(hashi_gba_audio_context*, const void* data, size_t bytes);
#ifdef __cplusplus
}
#endif
