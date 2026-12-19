// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_timers.h"
#include <assert.h>
#include <stdio.h>
static unsigned calls[4],irqs[4];static uint64_t last[4];
static void overflow(void* u,unsigned i,uint64_t cycle,int irq){(void)u;++calls[i];irqs[i]+=(unsigned)irq;last[i]=cycle;}
int main(void){
  HashiGbaTimers t;hashi_gba_timers_init(&t,overflow,0);
  assert(hashi_gba_timer_reload(&t,0,0,65532));assert(t.timer[0].counter==0);
  assert(hashi_gba_timer_control(&t,0,0,0xc0));assert(t.timer[0].counter==65532);
  assert(hashi_gba_timers_next(&t)==4);
  assert(hashi_gba_timer_reload(&t,0,1,65534));assert(hashi_gba_timer_control(&t,0,1,0xc4));
  assert(hashi_gba_timers_advance(&t,3));assert(t.timer[0].counter==65535 && !calls[0]);
  assert(hashi_gba_timers_advance(&t,8));assert(calls[0]==2 && calls[1]==1 && last[0]==8 && last[1]==8 && irqs[1]==1);
  assert(hashi_gba_timer_reload(&t,8,0,65535));assert(t.timer[0].counter==65532);
  assert(hashi_gba_timers_advance(&t,13));assert(calls[0]==4 && t.timer[0].counter==65535);
  assert(hashi_gba_timer_control(&t,13,0,0));assert(hashi_gba_timers_advance(&t,100));assert(calls[0]==4);
  assert(hashi_gba_timer_control(&t,100,0,0x81));assert(hashi_gba_timers_next(&t)==164);
  assert(hashi_gba_timers_advance(&t,163));assert(calls[0]==4);assert(hashi_gba_timers_advance(&t,164));assert(calls[0]==5);
  assert(!hashi_gba_timers_advance(&t,163));assert(!hashi_gba_timer_control(&t,164,4,0));
  puts("PASS native timers: reload/start, prescaler, cascade, timestamped IRQ, stopped state");
}
