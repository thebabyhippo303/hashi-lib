// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// The PROVISIONAL BIOS timing model reproduces the reference measurements it was fitted to (tolerances as fitted).
#undef NDEBUG
#include "hashi/gba_bios_timing.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static int near(uint32_t got,uint32_t want,uint32_t tol){return got+tol>=want && got<=want+tol;}
int main(void){
  // CpuSet / CpuFastSet classes measured on the reference (count | fill<<24 | word<<26)
  assert(near(hashi_gba_bios_timing_copy(0x0b,0x03007e20,0x03005ba0,60|(1u<<24)|(1u<<26)),430,10));
  assert(near(hashi_gba_bios_timing_copy(0x0b,0x0800023c,0x03005c90,16|(1u<<26)),291,10));
  assert(near(hashi_gba_bios_timing_copy(0x0b,0x08046e2c,0x03000508,224|(1u<<26)),3203,10));
  assert(near(hashi_gba_bios_timing_copy(0x0b,0x02030000,0x06007000,1024),11331,12));
  assert(near(hashi_gba_bios_timing_copy(0x0b,0x08d70660,0x05000000,64),835,10));
  assert(near(hashi_gba_bios_timing_copy(0x0b,0x05000000,0x02003800,128|(1u<<26)),1987,10));
  assert(near(hashi_gba_bios_timing_copy(0x0c,0x03007e14,0x03000890,1024|(1u<<24)),1751,40));
  assert(near(hashi_gba_bios_timing_copy(0x0c,0x08fd1a44,0x06010000,2176),15589,12));
  assert(near(hashi_gba_bios_timing_copy(0x0c,0x02030000,0x0600e000,512),4619,10));
  assert(near(hashi_gba_bios_timing_copy(0x0c,0x03001000,0x03002000,42),213,10));
  // an unmeasured class falls back to the bus formula and stays in a sane band
  const uint32_t f=hashi_gba_bios_timing_copy(0x0b,0x02000000,0x03000000,100|(1u<<26));
  assert(f>100*5 && f<100*20);
  // LZ77 measured calls: (literals, matches, match_bytes) -> clocks
  assert(near(hashi_gba_bios_timing_lz77(0x12,502,65,778),23212,300));
  assert(near(hashi_gba_bios_timing_lz77(0x12,98,457,6238),103562,300));
  assert(near(hashi_gba_bios_timing_lz77(0x12,871,82,1177),37466,300));
  assert(near(hashi_gba_bios_timing_lz77(0x11,659,88,1389),35560,800));
  // fight-era classes and the arithmetic services (reference means/ranges)
  assert(near(hashi_gba_bios_timing_copy(0x0c,0x02030000,0x06000000,640),5760,15));
  assert(near(hashi_gba_bios_timing_copy(0x0c,0x03001000,0x03002000,256),816,15) && near(hashi_gba_bios_timing_copy(0x0c,0x03001000,0x03002000,42),213,15));
  assert(near(hashi_gba_bios_timing_copy(0x0b,0x03001000,0x06000000,512),4680,15));
  assert(near(hashi_gba_bios_timing_copy(0x0b,0x03007e18,0x03006000,4880|(1u<<24)),29370,40));
  assert(near(hashi_gba_bios_timing_div(0x00010000,0x00000100),127,15) && near(hashi_gba_bios_timing_div(0x00010000,0x000000f8),191,15));
  assert(hashi_gba_bios_timing_div(1,1)>=70 && hashi_gba_bios_timing_div(0x7fffffff,1)<=500);
  assert(hashi_gba_bios_timing_arctan2(0,0)>=160 && hashi_gba_bios_timing_arctan2(0x7fff,0x7fff)<=650);
  assert(hashi_gba_bios_timing_other(0x0e,1)==159 && hashi_gba_bios_timing_other(0x0e,2)==317);
  assert(hashi_gba_bios_timing_ram_reset(3)==434324);
  assert(hashi_gba_bios_timing_ram_reset(0)==449 && hashi_gba_bios_timing_ram_reset(0xff)>hashi_gba_bios_timing_ram_reset(3));
  assert(hashi_gba_bios_timing_other(0x10,100)==70+1600);
  assert(hashi_gba_bios_timing_measured(0x0b) && hashi_gba_bios_timing_measured(0x12) && hashi_gba_bios_timing_measured(0x06) && !hashi_gba_bios_timing_measured(0x08));
  assert(hashi_gba_bios_region(0x08000000)==HASHI_GBA_REGION_ROM && hashi_gba_bios_region(0x0d000000)==HASHI_GBA_REGION_ROM && hashi_gba_bios_region(0x07000000)==HASHI_GBA_REGION_VIDEO && hashi_gba_bios_region(0x04000000)==HASHI_GBA_REGION_OTHER);
  puts("PASS provisional BIOS service timing reproduces its reference fits (CpuSet/CpuFastSet, LZ77, RegisterRamReset)");
  return 0;
}
