// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_clock.h"
#include <string.h>
static int before(const HashiGbaClock* c,unsigned a,unsigned b) {
  const HashiGbaEvent *x=c->events+a,*y=c->events+b;
  return x->deadline!=y->deadline ? x->deadline<y->deadline : x->priority!=y->priority ? x->priority<y->priority : a<b;
}
static void exchange(HashiGbaClock* c,unsigned a,unsigned b) {
  const uint16_t x=c->heap[a];c->heap[a]=c->heap[b];c->heap[b]=x;
  c->position[c->heap[a]]=(uint16_t)a;c->position[c->heap[b]]=(uint16_t)b;
}
static unsigned up(HashiGbaClock* c,unsigned at) {
  while(at && before(c,c->heap[at],c->heap[(at-1)/2])){unsigned parent=(at-1)/2;exchange(c,at,parent);at=parent;}
  return at;
}
static void down(HashiGbaClock* c,unsigned at) {
  for(;;){unsigned next=at,left=at*2+1,right=left+1;
    if(left<c->count && before(c,c->heap[left],c->heap[next]))next=left;
    if(right<c->count && before(c,c->heap[right],c->heap[next]))next=right;
    if(next==at)return;
    exchange(c,at,next);at=next;
  }
}
void hashi_gba_clock_init(HashiGbaClock* c,uint64_t now) {
  if(!c)return;
  memset(c,0,sizeof *c);c->now=now;
  for(unsigned i=0;i<HASHI_GBA_EVENT_CAPACITY;i++)c->position[i]=UINT16_MAX;
}
void hashi_gba_clock_cancel(HashiGbaClock* c,unsigned id) {
  if(!c || id>=HASHI_GBA_EVENT_CAPACITY || c->position[id]==UINT16_MAX)return;
  const unsigned at=c->position[id];c->position[id]=UINT16_MAX;--c->count;
  if(at<c->count){c->heap[at]=c->heap[c->count];c->position[c->heap[at]]=(uint16_t)at;down(c,up(c,at));}
}
int hashi_gba_clock_schedule(HashiGbaClock* c,unsigned id,uint64_t deadline,unsigned priority,uint32_t value) {
  if(!c || id>=HASHI_GBA_EVENT_CAPACITY || priority>UINT16_MAX || deadline<c->now || deadline==UINT64_MAX)return 0;
  hashi_gba_clock_cancel(c,id);
  c->events[id]=(HashiGbaEvent){deadline,value,(uint16_t)id,(uint16_t)priority};
  unsigned at=c->count++;c->heap[at]=(uint16_t)id;c->position[id]=(uint16_t)at;up(c,at);return 1;
}
uint64_t hashi_gba_clock_next(const HashiGbaClock* c) {return c && c->count ? c->events[c->heap[0]].deadline : UINT64_MAX;}
int hashi_gba_clock_pop(HashiGbaClock* c,uint64_t until,HashiGbaEvent* out) {
  if(!c || !out || !c->count || until<c->now || hashi_gba_clock_next(c)>until)return 0;
  *out=c->events[c->heap[0]];hashi_gba_clock_cancel(c,out->id);c->now=out->deadline;return 1;
}
int hashi_gba_clock_advance(HashiGbaClock* c,uint64_t until) {
  if(!c || until<c->now || (c->count && hashi_gba_clock_next(c)<=until))return 0;
  c->now=until;return 1;
}
