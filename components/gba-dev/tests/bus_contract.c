// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_bus.h"
#include <assert.h>
#include <stdio.h>
int main(void){
  HashiGbaBusControl b;hashi_gba_bus_init(&b);uint32_t cycles;
  assert(hashi_gba_bus_cost(&b,0x08000000,4,0,1,&cycles)==HASHI_GBA_BUS_OK && cycles==8);
  assert(hashi_gba_bus_cost(&b,0x08000004,4,1,1,&cycles)==HASHI_GBA_BUS_OK && cycles==6);
  hashi_gba_bus_waitcnt(&b,0x4014,0xffff);assert(b.waitcnt==0x4014);
  assert(hashi_gba_bus_cost(&b,0x08000004,2,1,1,&cycles)==HASHI_GBA_BUS_PREFETCH_REQUIRED && cycles==2);
  assert(hashi_gba_bus_cost(&b,0x08000004,4,1,0,&cycles)==HASHI_GBA_BUS_OK && cycles==4);
  assert(hashi_gba_bus_cost(&b,0x08020000,4,1,0,&cycles)==HASHI_GBA_BUS_OK && cycles==6);
  assert(hashi_gba_bus_cost(&b,0x02000000,4,0,0,&cycles)==HASHI_GBA_BUS_OK && cycles==6);
  assert(hashi_gba_bus_cost(&b,0x03000000,4,0,1,&cycles)==HASHI_GBA_BUS_OK && cycles==1);
  hashi_gba_bus_waitcnt(&b,0xffff,0xffff);assert(b.waitcnt==0x5fff);
  assert(hashi_gba_bus_cost(&b,0x0e000000,1,0,0,&cycles)==HASHI_GBA_BUS_OK && cycles==9);
  assert(hashi_gba_bus_cost(&b,0x0e000000,4,0,0,&cycles)==HASHI_GBA_BUS_INVALID);
  assert(!hashi_gba_bus_phase_qualified());
  // Hardware vector: Thumb STRH [SP]/NOP with3/1 waits costs7 disabled,
  //4 enabled. Data transfer precedes the following code-bus phase.
  uint32_t total;
  hashi_gba_bus_init(&b);hashi_gba_bus_waitcnt(&b,0x14,0xffff);
  assert(hashi_gba_bus_access(&b,0x08000100,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==4);
  assert(hashi_gba_bus_access(&b,0x03000000,2,0,0,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK);total=cycles;
  assert(hashi_gba_bus_access(&b,0x08000102,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK);total+=cycles;
  assert(hashi_gba_bus_access(&b,0x08000104,2,1,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK);total+=cycles;assert(total==7);
  hashi_gba_bus_waitcnt(&b,0x4014,0xffff);
  assert(hashi_gba_bus_access(&b,0x08000100,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK);
  assert(hashi_gba_bus_access(&b,0x03000000,2,0,0,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK);total=cycles;
  assert(hashi_gba_bus_access(&b,0x08000102,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==1);total+=cycles;
  assert(hashi_gba_bus_access(&b,0x08000104,2,1,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK);total+=cycles;assert(total==4);
  // Idle credits fill at most8halfwords, including a partial transfer.
  hashi_gba_bus_internal(&b,1,1);assert(b.prefetch_remaining==1 && !b.prefetch_count);
  hashi_gba_bus_internal(&b,1000,1);assert(b.prefetch_count==8);
  assert(hashi_gba_bus_access(&b,0x08000106,2,1,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==1);
  hashi_gba_bus_internal(&b,1,1);
  assert(hashi_gba_bus_access(&b,0x08000108,4,1,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==1 && b.prefetch_count==6);
  // ROM data and DMA steal the cartridge bus and invalidate opcode stream.
  assert(hashi_gba_bus_access(&b,0x08002000,4,0,0,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && !b.prefetch_active);
  assert(hashi_gba_bus_access(&b,0x0800010a,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==4);
  assert(hashi_gba_bus_access(&b,0x03000000,4,0,0,HASHI_GBA_BUS_DMA,&cycles)==HASHI_GBA_BUS_OK && !b.prefetch_active);
  //128KBboundary never gets a synthetic prefetched hit.
  assert(hashi_gba_bus_access(&b,0x0801fffe,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK);
  hashi_gba_bus_internal(&b,100,1);assert(b.prefetch_blocked && !b.prefetch_count);
  assert(hashi_gba_bus_access(&b,0x08020000,2,1,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==4);
  // A taken branch target breaks even an accidentally linear queue address.
  hashi_gba_bus_internal(&b,100,1);hashi_gba_bus_break(&b);
  assert(hashi_gba_bus_access(&b,0x08020002,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==4);
  // Disabled-prefetch I-cycle bug converts the continuing code phase S->N.
  hashi_gba_bus_waitcnt(&b,0x14,0xffff);
  assert(hashi_gba_bus_access(&b,0x08000100,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK);
  hashi_gba_bus_internal(&b,1,1);
  assert(hashi_gba_bus_access(&b,0x08000102,2,1,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==4);
  hashi_gba_bus_internal(&b,1,0);
  assert(hashi_gba_bus_access(&b,0x08000104,2,1,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && cycles==2);
  // RAM instructions never populate the cartridge opcode queue.
  assert(hashi_gba_bus_access(&b,0x03000000,2,0,1,HASHI_GBA_BUS_CPU,&cycles)==HASHI_GBA_BUS_OK && !b.prefetch_active);
  puts("PASS native WAITCNT/base costs, development prefetch8/partial/128KB/DMA/I-cycle and publishedSTRH vector");
}
