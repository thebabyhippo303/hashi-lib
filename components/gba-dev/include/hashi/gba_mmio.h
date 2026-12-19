// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include "hashi/gba_video.h"
#include "hashi/gba_lcd.h"
#include "hashi/gba_dma.h"
#include "hashi/gba_timers.h"
#include "hashi/gba_irq.h"
#include "hashi/gba_bus.h"
#include "hashi/gba_eeprom.h"
#include "hashi/gba_audio.h"
#ifdef __cplusplus
extern "C" {
#endif
// Host-owned GBA device collection. Console register values route to native
// Hashi components; core code sees only the shared CPU bus callbacks.
typedef struct HashiGbaMmio {
  HashiGbaVideo video;HashiGbaLcd lcd;HashiGbaDma dma;HashiGbaTimers timers;
  HashiGbaIrq irq;HashiGbaBusControl bus;
  HashiGbaEeprom* eeprom;size_t rom_bytes; // borrowed device; host owns lifecycle
  hashi_gba_audio_context* audio;uint64_t now;
  uint16_t keys,key_control;uint8_t post,halt;
  void* output_user;
  void (*samples)(void*,const int16_t*,size_t,unsigned);
} HashiGbaMmio;
int hashi_gba_mmio_init(HashiGbaMmio*,const hashi_gba_audio_config* output);
// DMA-ready returns now: caller must execute DMA units, not spin advance(now).
uint64_t hashi_gba_mmio_next(const HashiGbaMmio*);
int hashi_gba_mmio_attach_eeprom(HashiGbaMmio*,HashiGbaEeprom*,size_t rom_bytes);
// Call once at the start of each DMA unit (before its read), and on completion.
int hashi_gba_mmio_dma_unit(HashiGbaMmio*,unsigned channel);
int hashi_gba_mmio_dma_complete(HashiGbaMmio*,unsigned channel,int irq);
void hashi_gba_mmio_destroy(HashiGbaMmio*);
// Advance native timer/LCD/audio clocks.
int hashi_gba_mmio_advance(HashiGbaMmio*,uint64_t until);
int hashi_gba_mmio_read(void*,uint32_t address,unsigned width,uint32_t* value);
int hashi_gba_mmio_write(void*,uint32_t address,unsigned width,uint32_t value);
void hashi_gba_mmio_keys(HashiGbaMmio*,uint16_t pressed);
uint16_t hashi_gba_mmio_video_edge(HashiGbaMmio*,unsigned line,int hblank,int vblank);
// Shared BIOS01 device half: memory regions are reset separately by host.
int hashi_gba_mmio_reset_devices(HashiGbaMmio*,unsigned flags);
// Device state the official BIOS leaves behind when it jumps to the cartridge (measured on hardware;
// no BIOS bytes involved): DISPCNT 0080, DISPSTAT 0000, SOUNDCNT_H
// 880E (written), DMA3CNT_H 0000, TM0CNT_L counter FE94 (stopped), IE 0000, POSTFLG 01, beam at scan clock 157016.
// Call once after init, before running the game. PROVISIONAL: a hand-over capture, not a BIOS model.
int hashi_gba_mmio_apply_handover(HashiGbaMmio*);
// Device snapshot: video registers, LCD, DMA, timers, IRQ, bus, keys/post/halt, the clock and the audio core (hashi_gba_audio_save).
// The EEPROM and callbacks are not inside (owned elsewhere / rebound by the host). validate is side-effect free.
size_t hashi_gba_mmio_snapshot_size(const HashiGbaMmio*);
size_t hashi_gba_mmio_snapshot_save(const HashiGbaMmio*, uint8_t* out, size_t cap);
int hashi_gba_mmio_snapshot_validate(const HashiGbaMmio*, const uint8_t*, size_t);
int hashi_gba_mmio_snapshot_load(HashiGbaMmio*, const uint8_t*, size_t);
enum { HASHI_GBA_HANDOVER_SCAN_CLOCK=157016 };
#ifdef __cplusplus
}
#endif
