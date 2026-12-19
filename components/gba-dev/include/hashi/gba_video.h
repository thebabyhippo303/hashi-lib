// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Native display registers only. GPU receives immutable scene snapshots; no
// framebuffer or pixel renderer exists in this host device.
typedef struct HashiGbaVideo { uint8_t io[0x60]; } HashiGbaVideo;
void hashi_gba_video_init(HashiGbaVideo*);
void hashi_gba_video_force_blank(HashiGbaVideo*);
int hashi_gba_video_read(const HashiGbaVideo*,unsigned offset,uint16_t* value);
int hashi_gba_video_write(HashiGbaVideo*,unsigned offset,uint16_t value,uint16_t mask,uint16_t* irq);
// Host schedules actual LCD edges. Returns VBlank/HBlank/VCount IRQ request bits.
// Separating timing lets the shared event scheduler own all device deadlines.
uint16_t hashi_gba_video_position(HashiGbaVideo*,unsigned line,int hblank,int vblank);
#ifdef __cplusplus
}
#endif
