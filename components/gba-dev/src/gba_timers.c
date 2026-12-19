// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_timers.h"
#include <string.h>
static const unsigned divisor[4]={1,64,256,1024};
void hashi_gba_timers_init(HashiGbaTimers* t,void (*fn)(void*,unsigned,uint64_t,int),void* user){memset(t,0,sizeof *t);t->overflow=fn;t->user=user;}
uint64_t hashi_gba_timers_next(const HashiGbaTimers* t) {
  uint64_t next=UINT64_MAX;if(!t)return next;
  for(unsigned i=0;i<4;i++) {
    const HashiGbaTimer* timer=t->timer+i;
    if(!(timer->control&0x80) || (i && (timer->control&4)))continue;
    const uint64_t delta=(uint64_t)(65536u-timer->counter)*divisor[timer->control&3]-timer->phase;
    if(delta<UINT64_MAX-t->now && t->now+delta<next)next=t->now+delta;
  }
  return next;
}
int hashi_gba_timers_advance(HashiGbaTimers* t,uint64_t until) {
  if(!t || until<t->now || until==UINT64_MAX)return 0;
  while(t->now<until) {
    uint64_t next=hashi_gba_timers_next(t);if(next>until)next=until;
    const uint64_t elapsed=next-t->now;unsigned overflow=0;
    for(unsigned i=0;i<4;i++) {
      HashiGbaTimer* timer=t->timer+i;
      if(!(timer->control&0x80) || (i && (timer->control&4)))continue;
      const unsigned rate=divisor[timer->control&3];
      const uint64_t clocks=elapsed+timer->phase, count=timer->counter+clocks/rate;
      timer->phase=(uint16_t)(clocks%rate);
      if(count>=65536){timer->counter=(uint16_t)(timer->reload+count-65536);overflow|=1u<<i;}
      else timer->counter=(uint16_t)count;
    }
    t->now=next;
    for(unsigned i=0;i<4;i++)if(overflow&(1u<<i)) {
      if(t->overflow)t->overflow(t->user,i,next,(t->timer[i].control&0x40)!=0);
      if(i<3 && (t->timer[i+1].control&0x84)==0x84) {
        HashiGbaTimer* chained=t->timer+i+1;
        if(chained->counter==65535){chained->counter=chained->reload;overflow|=1u<<(i+1);}
        else ++chained->counter;
      }
    }
  }
  return 1;
}
int hashi_gba_timer_reload(HashiGbaTimers* t,uint64_t cycle,unsigned i,uint16_t value){
  if(!t || i>=4 || !hashi_gba_timers_advance(t,cycle))return 0;
  t->timer[i].reload=value;return 1;
}
int hashi_gba_timer_control(HashiGbaTimers* t,uint64_t cycle,unsigned i,uint16_t value){
  if(!t || i>=4 || !hashi_gba_timers_advance(t,cycle))return 0;
  HashiGbaTimer* timer=t->timer+i;value&=i?0xc7:0xc3;
  if((value&0x80) && !(timer->control&0x80)){timer->counter=timer->reload;timer->phase=0;}
  timer->control=value;timer->phase%=divisor[value&3];return 1;
}
