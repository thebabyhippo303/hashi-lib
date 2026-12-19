// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct HashiGbaTimer {uint16_t reload,counter,control,phase;} HashiGbaTimer;
typedef struct HashiGbaTimers {
  uint64_t now; HashiGbaTimer timer[4];
  // Host records IRQ/audio events at this native deadline. Do not reenter timers.
  void (*overflow)(void*,unsigned timer,uint64_t cycle,int irq);void* user;
} HashiGbaTimers;
void hashi_gba_timers_init(HashiGbaTimers*,void (*overflow)(void*,unsigned,uint64_t,int),void* user);
uint64_t hashi_gba_timers_next(const HashiGbaTimers*);
int hashi_gba_timers_advance(HashiGbaTimers*,uint64_t until);
int hashi_gba_timer_reload(HashiGbaTimers*,uint64_t cycle,unsigned timer,uint16_t value);
int hashi_gba_timer_control(HashiGbaTimers*,uint64_t cycle,unsigned timer,uint16_t value);
#ifdef __cplusplus
}
#endif
