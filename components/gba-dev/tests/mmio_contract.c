// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_mmio.h"
#include <assert.h>
#include <stdio.h>
static unsigned frames;static int16_t last_left;
static void output(void* user,const int16_t* pcm,size_t count,unsigned rate){(void)user;assert(rate==32768);frames+=(unsigned)count;last_left=pcm[(count-1)*2];}
int main(void){
  HashiGbaMmio io;
  const hashi_gba_audio_config cfg={0,output,0};assert(hashi_gba_mmio_init(&io,&cfg));uint32_t value;
  assert(hashi_gba_mmio_write(&io,0x04000204,2,0x4014));assert(hashi_gba_mmio_read(&io,0x04000204,2,&value) && value==0x4014);
  assert(hashi_gba_mmio_write(&io,0x04000084,2,0x008f));assert(hashi_gba_mmio_read(&io,0x04000084,2,&value) && value==0x80);
  assert(hashi_gba_mmio_write(&io,0x04000082,2,0x0304));assert(hashi_gba_mmio_write(&io,0x040000a0,4,0x04030201));
  assert(hashi_gba_mmio_write(&io,0x04000100,4,0x00c0fe00));assert(hashi_gba_mmio_advance(&io,1024));
  assert(frames==2 && last_left==256);assert(hashi_gba_mmio_read(&io,0x04000202,2,&value) && (value&8));
  assert(hashi_gba_mmio_write(&io,0x04000200,2,8));assert(hashi_gba_mmio_write(&io,0x04000208,2,1));assert(hashi_gba_irq_asserted(&io.irq));
  assert(hashi_gba_mmio_write(&io,0x04000202,2,8));assert(!hashi_gba_irq_asserted(&io.irq));
  assert(hashi_gba_mmio_write(&io,0x040000d4,4,0x08000000));assert(hashi_gba_mmio_write(&io,0x040000d8,4,0x02000000));
  assert(hashi_gba_mmio_write(&io,0x040000dc,4,0x84000001));assert(io.dma.pending==8);
  hashi_gba_mmio_keys(&io,1);assert(hashi_gba_mmio_read(&io,0x04000130,2,&value) && value==0x3fe);
  assert(hashi_gba_mmio_write(&io,0x04000128,2,0x2003));assert(hashi_gba_mmio_read(&io,0x04000128,2,&value) && value==0); // serial port registers are not implemented: ignored, read zero
  assert(hashi_gba_mmio_reset_devices(&io,3));assert(!hashi_gba_mmio_reset_devices(&io,0x80));
  assert(hashi_gba_mmio_write(&io,0x04000063,1,8)); // byte writes preserve the other register half
  assert(hashi_gba_mmio_read(&io,0x04000062,2,&value) && value==0x0800);
  assert(!hashi_gba_mmio_read(&io,0x040003f0,2,&value));
  assert(hashi_gba_mmio_next(&io)==io.now); // pending DMA must be serviced instead of spinning
  hashi_gba_mmio_destroy(&io);puts("PASS shared native MMIO routes video/DMA/timers/IRQ/keypad/WAITCNT and Hashi GBA audio");
}
