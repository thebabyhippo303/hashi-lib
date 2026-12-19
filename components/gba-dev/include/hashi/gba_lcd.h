// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { HASHI_GBA_LINE_CLOCKS=1232,HASHI_GBA_FRAME_CLOCKS=280896,HASHI_GBA_HBLANK_START=1006 };
typedef struct HashiGbaLcd {
  uint64_t now,next,frames;uint16_t line;uint8_t hblank;
  void* user;void (*edge)(void*,uint64_t cycle,unsigned line,int hblank,int vblank);
} HashiGbaLcd;
void hashi_gba_lcd_init(HashiGbaLcd*,void (*edge)(void*,uint64_t,unsigned,int,int),void* user);
int hashi_gba_lcd_advance(HashiGbaLcd*,uint64_t until);
// Place the beam at scan_clock (0..280895) within the current frame without firing edges; `now` is kept.
// Used to start from a hand-over state captured mid-frame. 0 on an out-of-range clock.
int hashi_gba_lcd_seek(HashiGbaLcd*,uint32_t scan_clock);
#ifdef __cplusplus
}
#endif
