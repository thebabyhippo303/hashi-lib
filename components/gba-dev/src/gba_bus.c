// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_bus.h"
#include <string.h>
void hashi_gba_bus_init(HashiGbaBusControl* b){if(b)memset(b,0,sizeof *b);}
void hashi_gba_bus_break(HashiGbaBusControl* b){if(b){b->prefetch_head=b->prefetch_tail=b->prefetch_remaining=0;b->prefetch_count=b->prefetch_active=b->prefetch_blocked=b->disabled_i_nonseq=0;}}
void hashi_gba_bus_waitcnt(HashiGbaBusControl* b,uint16_t value,uint16_t mask){if(b){mask&=0x5fff;uint16_t next=(b->waitcnt&~mask)|(value&mask);if(next!=b->waitcnt)hashi_gba_bus_break(b);b->waitcnt=next;}}
HashiGbaBusCostResult hashi_gba_bus_cost(const HashiGbaBusControl* b,uint32_t address,unsigned width,int sequential,int fetch,uint32_t* clocks){
  if(!b || !clocks || (width!=1 && width!=2 && width!=4) || (address&(width-1)))return HASHI_GBA_BUS_INVALID;
  const unsigned region=address>>24;
  if(region==0 || region==3 || region==4 || region==7){*clocks=1;return HASHI_GBA_BUS_OK;}
  if(region==2){*clocks=width==4?6:3;return HASHI_GBA_BUS_OK;}
  if(region==5 || region==6){*clocks=width==4?2:1;return HASHI_GBA_BUS_OK;}
  static const unsigned first[4]={4,3,2,8};
  if(region>=8 && region<=13){
    const unsigned bank=(region-8)/2;
    const unsigned n=1+first[(b->waitcnt>>(2+bank*3))&3];
    const unsigned s=1+((b->waitcnt&(1u<<(4+bank*3)))?1u:2u<<bank);
    if(!(address&0x1ffff))sequential=0;
    *clocks=(sequential?s:n)+(width==4?s:0);
    return fetch && (b->waitcnt&0x4000)?HASHI_GBA_BUS_PREFETCH_REQUIRED:HASHI_GBA_BUS_OK;
  }
  if((region==14 || region==15) && width==1){*clocks=1+first[b->waitcnt&3];return HASHI_GBA_BUS_OK;}
  return HASHI_GBA_BUS_INVALID;
}

/* Source-backed development model: GBATEK GBA System Control/GamePak Prefetch,
 * and a public 2015-06-27 hardware test writeup of GamePak prefetch cycle counting.
 * Queue boundaries/partial phases remain externally hardware-unqualified. */
static int rom_address(uint32_t at){return at>=0x08000000u && at<0x0e000000u;}
static uint32_t sequential_half(const HashiGbaBusControl* b,uint32_t at){
 unsigned bank=((at>>24)-8)/2;return 1+((b->waitcnt&(1u<<(4+bank*3)))?1u:2u<<bank);
}
static void credit(HashiGbaBusControl* b,uint32_t clocks){
 if(!(b->waitcnt&0x4000) || !b->prefetch_active || b->prefetch_blocked)return;
 while(clocks && b->prefetch_count<8){
  if(!rom_address(b->prefetch_tail) || !(b->prefetch_tail&0x1ffffu)){b->prefetch_blocked=1;b->prefetch_remaining=0;return;}
  if(!b->prefetch_remaining)b->prefetch_remaining=sequential_half(b,b->prefetch_tail);
  if(clocks<b->prefetch_remaining){b->prefetch_remaining-=clocks;return;}
  clocks-=b->prefetch_remaining;b->prefetch_remaining=0;b->prefetch_count++;b->prefetch_tail+=2;
 }
}
static void stream_after(HashiGbaBusControl* b,uint32_t address,unsigned width){
 hashi_gba_bus_break(b);b->prefetch_head=b->prefetch_tail=address+width;b->prefetch_active=1;
 if(!rom_address(b->prefetch_tail) || !(b->prefetch_tail&0x1ffffu))b->prefetch_blocked=1;
}
void hashi_gba_bus_internal(HashiGbaBusControl* b,uint32_t clocks,int code_continues){
 if(!b || !clocks || !code_continues || !b->prefetch_active)return;
 if(b->waitcnt&0x4000)credit(b,clocks);else b->disabled_i_nonseq=1;
}
HashiGbaBusCostResult hashi_gba_bus_access(HashiGbaBusControl* b,uint32_t address,unsigned width,int sequential,int fetch,HashiGbaBusMaster master,uint32_t* clocks){
 if(!b || !clocks || (fetch && width==1) || (master!=HASHI_GBA_BUS_CPU && master!=HASHI_GBA_BUS_DMA))return HASHI_GBA_BUS_INVALID;
 // Prefetch-hit fast path: exactly the queue-hit outcome below (1 cycle), taken before the
 // physical cost is computed. Guards mirror bus_cost validation (width 2/4, aligned).
 if(fetch && master==HASHI_GBA_BUS_CPU && (b->waitcnt&0x4000) && b->prefetch_active && address==b->prefetch_head && (address&0x1ffffu) && rom_address(address) && (width==2 || width==4) && !(address&(width-1))){
  const unsigned words=width==4?2:1;
  if(b->prefetch_count>=words){
   b->prefetch_count=(uint8_t)(b->prefetch_count-words);b->prefetch_head+=words*2;*clocks=1;credit(b,1);return HASHI_GBA_BUS_OK;
  }
 }
 uint32_t physical;HashiGbaBusCostResult result=hashi_gba_bus_cost(b,address,width,sequential,fetch,&physical);
 if(result==HASHI_GBA_BUS_INVALID)return result;
 const int rom=rom_address(address);
 if(master==HASHI_GBA_BUS_DMA || (rom && !fetch) || (address>>24)>=14){hashi_gba_bus_break(b);*clocks=physical;return HASHI_GBA_BUS_OK;}
 if(!fetch){credit(b,physical);*clocks=physical;return HASHI_GBA_BUS_OK;}
 if(!rom){hashi_gba_bus_break(b);*clocks=physical;return HASHI_GBA_BUS_OK;}
 if(!(b->waitcnt&0x4000)){
  if(b->disabled_i_nonseq && b->prefetch_active)result=hashi_gba_bus_cost(b,address,width,0,0,&physical);
  stream_after(b,address,width);*clocks=physical;return result;
 }
 const unsigned words=width==4?2:1;
 if(b->prefetch_active && address==b->prefetch_head && (address&0x1ffffu)){
  if(b->prefetch_count>=words){
   b->prefetch_count=(uint8_t)(b->prefetch_count-words);b->prefetch_head+=words*2;*clocks=1;credit(b,1);return HASHI_GBA_BUS_OK;
  }
  const unsigned missing=words-b->prefetch_count;
  /* Background cannot cross a 128KB block. A demand there starts a new N
   * stream; no invented prefetched value is supplied across that boundary. */
  if(b->prefetch_blocked || !(b->prefetch_tail&0x1ffffu)){
   stream_after(b,address,width);*clocks=physical;return HASHI_GBA_BUS_OK;
  }
  uint32_t remaining=b->prefetch_remaining?b->prefetch_remaining:sequential_half(b,b->prefetch_tail);
  uint32_t elapsed=remaining+(missing-1)*sequential_half(b,b->prefetch_tail);
  b->prefetch_head=address+width;b->prefetch_tail=b->prefetch_head;b->prefetch_count=0;b->prefetch_remaining=0;
  b->prefetch_blocked=!rom_address(b->prefetch_tail) || !(b->prefetch_tail&0x1ffffu);
  *clocks=elapsed?elapsed:1;return HASHI_GBA_BUS_OK;
 }
 stream_after(b,address,width);*clocks=physical;return HASHI_GBA_BUS_OK;
}
int hashi_gba_bus_phase_qualified(void){return 0;}
