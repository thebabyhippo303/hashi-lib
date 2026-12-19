// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_dma.h"
#include <assert.h>
#include <stdio.h>
static unsigned read_count,write_count,completion,last_channel;static uint32_t destinations[32];
static int read_bus(void* u,unsigned ch,uint32_t address,unsigned width,int seq,uint32_t* value){(void)u;(void)seq;(void)width;++read_count;last_channel=ch;*value=address;return 1;}
static int write_bus(void* u,unsigned ch,uint32_t address,unsigned width,int seq,uint32_t value){(void)u;(void)ch;(void)width;(void)seq;(void)value;destinations[write_count++]=address;return 1;}
static void done(void* u,unsigned ch,int irq){(void)u;(void)ch;(void)irq;++completion;}
int main(void){
  HashiGbaDma d;hashi_gba_dma_init(&d);HashiGbaDmaBus bus={0,read_bus,write_bus,done};
  d.channel[3].source=0x08000000;d.channel[3].destination=0x02000000;d.channel[3].count=3;
  assert(hashi_gba_dma_control(&d,3,0xc400));assert(hashi_gba_dma_step(&d,&bus)==1 && last_channel==3);
  d.channel[0].source=0x02000010;d.channel[0].destination=0x03000000;d.channel[0].count=1;
  assert(hashi_gba_dma_control(&d,0,0x8000));assert(hashi_gba_dma_step(&d,&bus)==1 && last_channel==0);
  assert(hashi_gba_dma_step(&d,&bus)==1 && last_channel==3);assert(hashi_gba_dma_step(&d,&bus)==1);
  assert(!hashi_gba_dma_busy(&d) && completion==2 && read_count==4 && write_count==4);
  assert(destinations[0]==0x02000000 && destinations[2]==0x02000004 && destinations[3]==0x02000008);
  d.channel[2].source=0x02000020;d.channel[2].destination=0x06000000;d.channel[2].count=2;
  assert(hashi_gba_dma_control(&d,2,0xa260));assert(!hashi_gba_dma_busy(&d));
  hashi_gba_dma_trigger(&d,2);while(hashi_gba_dma_busy(&d))assert(hashi_gba_dma_step(&d,&bus)==1);
  assert(d.channel[2].current_destination==0x06000000 && d.channel[2].current_source==0x02000024);
  assert(hashi_gba_dma_control(&d,2,0));
  d.channel[1].source=0x02000000;d.channel[1].destination=0x040000a0;d.channel[1].count=99;
  assert(hashi_gba_dma_control(&d,1,0xb640));hashi_gba_dma_sound(&d,0);
  const unsigned before=write_count;while(hashi_gba_dma_busy(&d))assert(hashi_gba_dma_step(&d,&bus)==1);
  assert(write_count-before==4 && d.channel[1].current_source==0x02000010);
  for(unsigned i=before;i<write_count;i++)assert(destinations[i]==0x040000a0);
  assert(!hashi_gba_dma_control(&d,0,0x8180));
  hashi_gba_dma_init(&d);
  assert(hashi_gba_dma_write(&d,0xd4,4,0x0804a1cc));assert(hashi_gba_dma_write(&d,0xd8,4,0x03005190));
  assert(hashi_gba_dma_write(&d,0xdc,4,0x84000002));
  assert(d.channel[3].source==0x0804a1cc && d.channel[3].destination==0x03005190 && d.channel[3].count==2 && (d.pending&8));
  uint32_t v;assert(hashi_gba_dma_read(&d,0xdc,4,&v) && v==0x84000000);assert(!hashi_gba_dma_read(&d,0xd4,4,&v));
  assert(hashi_gba_dma_step(&d,&bus)==1);assert(hashi_gba_dma_step(&d,&bus)==1);
  assert(!hashi_gba_dma_busy(&d));
  puts("PASS native DMA unit arbitration, address modes, repeat/reload and Direct Sound bursts");
}
