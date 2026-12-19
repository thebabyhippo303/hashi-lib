// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct HashiGbaDmaChannel {
  uint32_t source,destination,current_source,current_destination,remaining;
  uint16_t count,control; uint8_t active,sound,sequential;
} HashiGbaDmaChannel;
typedef struct HashiGbaDma {
  HashiGbaDmaChannel channel[4]; uint8_t pending;
} HashiGbaDma;
typedef struct HashiGbaDmaBus {
  void* user;
  int (*read)(void*,unsigned channel,uint32_t address,unsigned width,int sequential,uint32_t* value);
  int (*write)(void*,unsigned channel,uint32_t address,unsigned width,int sequential,uint32_t value);
  void (*complete)(void*,unsigned channel,int irq);
} HashiGbaDmaBus;
void hashi_gba_dma_init(HashiGbaDma*);
// Native MMIO offsets0xB0..0xDF, aligned widths1/2/4. Enable effects apply after
// the full register transfer is assembled; actual DMA work waits for host boundary.
int hashi_gba_dma_write(HashiGbaDma*,unsigned offset,unsigned width,uint32_t value);
int hashi_gba_dma_read(const HashiGbaDma*,unsigned offset,unsigned width,uint32_t* value);
// Configure source/destination/count while disabled. Control enable latches them.
int hashi_gba_dma_control(HashiGbaDma*,unsigned channel,uint16_t control);
void hashi_gba_dma_trigger(HashiGbaDma*,unsigned timing); // 1 VBlank,2 HBlank
void hashi_gba_dma_sound(HashiGbaDma*,unsigned sound_channel);
// One highest-priority native transfer unit. 1=transferred,0=idle,-1=fault.
// Host owns startup/physical bus timing and CPU suspension. Callback may enqueue
// a higher-priority request; controller register writes must wait until step ends.
int hashi_gba_dma_step(HashiGbaDma*,const HashiGbaDmaBus*);
int hashi_gba_dma_busy(const HashiGbaDma*);
#ifdef __cplusplus
}
#endif
