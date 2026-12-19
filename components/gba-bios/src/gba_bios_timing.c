// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// PROVISIONAL BIOS service timing; see the header for provenance. Fixed-point: costs in 1/1000 cycles.
#include "hashi/gba_bios_timing.h"
HashiGbaBiosRegion hashi_gba_bios_region(uint32_t a){
  switch(a>>24){case 2:return HASHI_GBA_REGION_EWRAM;case 3:return HASHI_GBA_REGION_IWRAM;case 5:case 6:case 7:return HASHI_GBA_REGION_VIDEO;
    case 8:case 9:case 10:case 11:case 12:case 13:return HASHI_GBA_REGION_ROM;default:return HASHI_GBA_REGION_OTHER;}
}
typedef struct Fit {unsigned service,word,fill;HashiGbaBiosRegion src,dst;uint32_t base,per_unit_milli;} Fit;
// Measured classes (measured fit, max error 10 cycles). CpuFastSet moves 32-bit words whatever the width bit says.
static const Fit fits[]={
  {0x0b,0,0,HASHI_GBA_REGION_EWRAM,HASHI_GBA_REGION_VIDEO,0,11065},
  {0x0b,0,0,HASHI_GBA_REGION_ROM,HASHI_GBA_REGION_VIDEO,69,11990},
  {0x0b,1,0,HASHI_GBA_REGION_ROM,HASHI_GBA_REGION_IWRAM,67,14000},
  {0x0b,1,0,HASHI_GBA_REGION_VIDEO,HASHI_GBA_REGION_EWRAM,0,15523},
  {0x0b,1,1,HASHI_GBA_REGION_OTHER,HASHI_GBA_REGION_IWRAM,70,6000},
  {0x0b,0,0,HASHI_GBA_REGION_IWRAM,HASHI_GBA_REGION_VIDEO,70,9004},
  {0x0b,0,0,HASHI_GBA_REGION_ROM,HASHI_GBA_REGION_EWRAM,69,14375},
  {0x0b,0,1,HASHI_GBA_REGION_OTHER,HASHI_GBA_REGION_IWRAM,70,6004},
  {0x0c,1,0,HASHI_GBA_REGION_EWRAM,HASHI_GBA_REGION_VIDEO,0,9021},
  {0x0c,1,0,HASHI_GBA_REGION_IWRAM,HASHI_GBA_REGION_IWRAM,95,2818},
  {0x0c,1,0,HASHI_GBA_REGION_ROM,HASHI_GBA_REGION_VIDEO,75,7128},
  {0x0c,1,0,HASHI_GBA_REGION_ROM,HASHI_GBA_REGION_EWRAM,75,11125},
  {0x0c,1,0,HASHI_GBA_REGION_VIDEO,HASHI_GBA_REGION_EWRAM,0,9146},
  {0x0c,1,1,HASHI_GBA_REGION_OTHER,HASHI_GBA_REGION_IWRAM,0,1710},
};
// Fallback for unmeasured classes: loop overhead plus per-access bus costs consistent with the fits above
// (16-bit: IWRAM 1, video 2, EWRAM 3, ROM 4; 32-bit doubles the 16-bit-bus regions; IWRAM stays 1).
static uint32_t access_milli(HashiGbaBiosRegion r,int word){
  switch(r){case HASHI_GBA_REGION_IWRAM:return 1000;case HASHI_GBA_REGION_VIDEO:return word?4000:2000;case HASHI_GBA_REGION_EWRAM:return word?6000:3000;
    case HASHI_GBA_REGION_ROM:return word?8000:4000;default:return word?8000:4000;}
}
uint32_t hashi_gba_bios_timing_copy(unsigned service,uint32_t source,uint32_t destination,uint32_t control){
  const uint32_t count=control&0x1fffff;const int fill=(control>>24)&1;int word=(control>>26)&1;
  if(service==0x0c)word=1;
  const HashiGbaBiosRegion s=fill?HASHI_GBA_REGION_OTHER:hashi_gba_bios_region(source),d=hashi_gba_bios_region(destination);
  for(unsigned i=0;i<sizeof fits/sizeof *fits;i++){
    const Fit* f=fits+i;
    if(f->service==service && f->word==(unsigned)word && f->fill==(unsigned)fill && f->src==s && f->dst==d)
      return f->base+(uint32_t)(((uint64_t)count*f->per_unit_milli+500)/1000);
  }
  const uint32_t loop=service==0x0c?3070:5000; // per-unit loop overhead implied by the measured classes
  const uint32_t per=loop+(fill?0:access_milli(s,word))+access_milli(d,word);
  return 70+(uint32_t)(((uint64_t)count*per+500)/1000);
}
uint32_t hashi_gba_bios_timing_lz77(unsigned service,uint32_t literals,uint32_t matches,uint32_t match_bytes){
  (void)service; // the WRAM variant is within 2% of the VRAM fit on the four calls observed; one model until more data exists
  const uint64_t milli=84000ull+20755ull*literals+23505ull*matches+14538ull*match_bytes;
  return (uint32_t)((milli+500)/1000);
}
uint32_t hashi_gba_bios_timing_ram_reset(unsigned flags){
  // Measured: flags 3 (EWRAM + IWRAM) = 434324. Split by the fitted fill speeds (EWRAM 6.41/word, IWRAM 1.71/word); the
  // video regions use the video fill speed guess (2.5/word). Base 449 closes the measured total.
  uint64_t milli=449000;
  if(flags&1)milli+=(uint64_t)(0x40000/4)*6410;
  if(flags&2)milli+=(uint64_t)((0x8000-512)/4)*1710;
  if(flags&4)milli+=(uint64_t)(0x400/4)*2500;
  if(flags&8)milli+=(uint64_t)(0x18000/4)*2500;
  if(flags&16)milli+=(uint64_t)(0x400/4)*2500;
  if(flags&0xe0)milli+=20000; // register resets: placeholder
  return (uint32_t)((milli+500)/1000);
}
static unsigned bits_of(uint32_t v){unsigned n=0;while(v){n++;v>>=1;}return n;}
static uint32_t magnitude(uint32_t v){return (v&0x80000000u)?(uint32_t)(0u-v):v;}
// Div (0x06): fitted on 131745 reference calls (mean error 12 cycles): the loop cost grows with the quotient's bit width.
uint32_t hashi_gba_bios_timing_div(uint32_t numerator,uint32_t denominator){
  // fitted (mean error 9 cycles, max 53): 95 + 16.5*max(0,bits(n)-bits(d)) - 7.3*bits(q) + 4.3*popcount(q) + 11.6*neg(n) - 26.8*exact
  const uint32_t an=magnitude(numerator),ad=denominator?magnitude(denominator):1u;const uint32_t q=ad?an/ad:0;
  const unsigned bn=bits_of(an),bd=bits_of(ad),bq=bits_of(q);unsigned pq=0;for(uint32_t v=q;v;v&=v-1)pq++;
  int64_t milli=94960+16530*(int64_t)(bn>bd?bn-bd:0)-7320*(int64_t)bq+4340*(int64_t)pq+((numerator&0x80000000u)?11550:0)-((ad && an%ad==0)?26760:0);
  if (milli < 70000) milli = 70000;
  return (uint32_t)((milli + 500) / 1000);
}
// ArcTan2 (0x0a): fitted on 9282 reference calls (mean error 15 cycles); arguments are signed 16-bit x and y.
uint32_t hashi_gba_bios_timing_arctan2(uint32_t x,uint32_t y){
  const int32_t sx=(int16_t)(x&0xffffu),sy=(int16_t)(y&0xffffu);const uint32_t ax=sx<0?(uint32_t)-sx:(uint32_t)sx,ay=sy<0?(uint32_t)-sy:(uint32_t)sy;
  const int64_t milli=163530+6000*(int64_t)bits_of(ax)+23910*(int64_t)bits_of(ay)+(sx<0?1490:0)+(sy<0?10830:0)+(ax>ay?24590:0);
  return (uint32_t)((milli+500)/1000);
}
uint32_t hashi_gba_bios_timing_other(unsigned service,uint32_t out_bytes){
  switch(service){ // BgAffineSet measured (count 1: 155..183, mean 158.5); the rest are placeholders, not measured
    case 0x06:case 0x07:return 183;case 0x08:return 150;case 0x09:return 150;case 0x0a:return 268;
    case 0x0e:case 0x0f:return (uint32_t)(((uint64_t)out_bytes*158500ull+500)/1000);
    case 0x10:return 70+16*out_bytes;case 0x13:return 70+20*out_bytes;case 0x14:case 0x15:return 70+12*out_bytes;
    case 0x16:case 0x17:case 0x18:return 70+10*out_bytes;
    default:return 70;
  }
}
int hashi_gba_bios_timing_measured(unsigned service){return service==0x01 || service==0x06 || service==0x0a || service==0x0b || service==0x0c || service==0x0e || service==0x11 || service==0x12;}
