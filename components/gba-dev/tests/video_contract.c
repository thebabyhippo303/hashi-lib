// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_video.h"
#include <assert.h>
#include <stdio.h>
int main(void){
  HashiGbaVideo v;hashi_gba_video_init(&v);uint16_t value,irq;
  assert(hashi_gba_video_read(&v,0,&value) && value==0x80);
  assert(hashi_gba_video_write(&v,4,(160u<<8)|0x38,0xffff,&irq));
  assert(hashi_gba_video_position(&v,159,0,0)==0);
  assert(hashi_gba_video_position(&v,159,1,0)==2);
  assert(hashi_gba_video_position(&v,160,0,1)==5);
  assert(hashi_gba_video_read(&v,6,&value) && value==160);
  assert(hashi_gba_video_write(&v,6,1,0xffff,&irq));assert(hashi_gba_video_read(&v,6,&value) && value==160);
  assert(hashi_gba_video_position(&v,160,0,1)==0);
  assert(hashi_gba_video_write(&v,0x10,0xffff,0xffff,&irq));assert(v.io[0x10]==255 && v.io[0x11]==1);
  assert(!hashi_gba_video_read(&v,0x10,&value));
  assert(hashi_gba_video_write(&v,0,0x1700,0xffff,&irq));hashi_gba_video_force_blank(&v);
  assert(hashi_gba_video_read(&v,0,&value) && value==0x80);
  assert(hashi_gba_video_write(&v,0x48,0xffff,0xffff,&irq));assert(hashi_gba_video_read(&v,0x48,&value) && value==0x3f3f);
  puts("PASS native display register masks, readonly/writeonly boundaries and edge-triggered LCD IRQs");
}
