// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_clock.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
  HashiGbaClock c;hashi_gba_clock_init(&c,0);HashiGbaEvent event;
  assert(hashi_gba_clock_next(&c)==UINT64_MAX);
  for(unsigned i=64;i--;)assert(hashi_gba_clock_schedule(&c,i,100,i%4,i*7));
  assert(!hashi_gba_clock_advance(&c,100));
  for(unsigned priority=0;priority<4;priority++)for(unsigned i=priority;i<64;i+=4) {
    assert(hashi_gba_clock_pop(&c,100,&event));assert(event.id==i && event.value==i*7);
  }
  assert(!c.count && c.now==100);
  assert(!hashi_gba_clock_schedule(&c,0,99,0,0));
  assert(!hashi_gba_clock_schedule(&c,64,101,0,0));
  for(unsigned round=0;round<1000;round++) {
    const uint64_t base=100+round*100;
    for(unsigned i=0;i<64;i++)assert(hashi_gba_clock_schedule(&c,i,base+64-i,0,i));
    for(unsigned i=0;i<64;i+=2)hashi_gba_clock_cancel(&c,i);
    for(unsigned i=1;i<64;i+=2)assert(hashi_gba_clock_schedule(&c,i,base+i,0,i));
    for(unsigned i=1;i<64;i+=2){assert(hashi_gba_clock_pop(&c,base+99,&event));assert(event.id==i && event.deadline==base+i);}
    assert(hashi_gba_clock_advance(&c,base+99));
  }
  puts("PASS native host clock ordering, replacement, cancellation and monotonic deadlines");
}
