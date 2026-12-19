// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_mmio.h"
#include "hashi/gba_memory.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
typedef struct Test {HashiGbaMmio io;HashiGbaMemory* memory;uint64_t now;int fault;} Test;
static int dma_read(void* user,unsigned channel,uint32_t addr,unsigned width,int sequential,uint32_t* value){
  (void)sequential;Test* t=user;if(!hashi_gba_mmio_dma_unit(&t->io,channel)){t->fault=1;return 0;}
  if(!hashi_gba_mmio_advance(&t->io,++t->now))return 0;
  return hashi_gba_memory_read(t->memory,addr,width,value);
}
static int dma_write(void* user,unsigned channel,uint32_t addr,unsigned width,int sequential,uint32_t value){
  (void)channel;(void)sequential;Test* t=user;if(!hashi_gba_mmio_advance(&t->io,++t->now))return 0;return hashi_gba_memory_write(t->memory,addr,width,value);
}
static void complete(void* user,unsigned channel,int irq){Test* t=user;if(!hashi_gba_mmio_dma_complete(&t->io,channel,irq))t->fault=1;}
static void start(Test* t,unsigned ch,uint32_t src,uint32_t dst,unsigned count){unsigned reg=0x040000b0+12*ch;assert(hashi_gba_mmio_write(&t->io,reg,4,src));assert(hashi_gba_mmio_write(&t->io,reg+4,4,dst));assert(hashi_gba_mmio_write(&t->io,reg+8,4,0x80000000u|count));}
static void drain(Test* t,HashiGbaDmaBus* bus){unsigned limit=1000;while(hashi_gba_dma_busy(&t->io.dma)){assert(limit--);assert(hashi_gba_dma_step(&t->io.dma,bus)==1);assert(!t->fault);}}
static unsigned request(Test* t,unsigned block,const uint8_t* bytes,unsigned stop){unsigned bits[81],n=0;bits[n++]=1;bits[n++]=bytes?0:1;for(int i=5;i>=0;i--)bits[n++]=(block>>i)&1;if(bytes)for(unsigned i=0;i<64;i++)bits[n++]=(bytes[i/8]>>(7-i%8))&1;bits[n++]=stop;for(unsigned i=0;i<n;i++)assert(hashi_gba_memory_write(t->memory,0x02000000+i*2,2,bits[i]));return n;}
int main(void){
  uint8_t* rom=calloc(1,0x1000000);assert(rom);Test t={0};assert(hashi_gba_mmio_init(&t.io,0));
  HashiGbaEepromConfig cfg={0x1000000,HASHI_GBA_EEPROM_512,0};HashiGbaEeprom* e=hashi_gba_eeprom_create(&cfg);assert(e);assert(hashi_gba_mmio_attach_eeprom(&t.io,e,cfg.rom_bytes));
  uint8_t image[512];for(unsigned i=0;i<sizeof image;i++)image[i]=(uint8_t)(i^0x5a);assert(hashi_gba_eeprom_load_image(e,image,sizeof image,HASHI_GBA_EEPROM_TRANSFER_ORDER)==HASHI_GBA_EEPROM_OK);
  HashiGbaMemoryDevices devices={&t.io,hashi_gba_mmio_read,hashi_gba_mmio_write};t.memory=hashi_gba_memory_create(rom,0x1000000,devices);assert(t.memory);HashiGbaDmaBus bus={&t,dma_read,dma_write,complete};
  uint32_t absent_sram; // an EEPROM cartridge has no SRAM/flash: byte probes read zero and writes retain nothing
  assert(hashi_gba_memory_read(t.memory,0x0e000008,1,&absent_sram) && absent_sram==0);
  assert(hashi_gba_memory_write(t.memory,0x0e000008,1,0x6d));
  assert(hashi_gba_memory_read(t.memory,0x0e000008,1,&absent_sram) && absent_sram==0);
  assert(!hashi_gba_memory_read(t.memory,0x0e000008,2,&absent_sram));
  assert(!hashi_gba_memory_write(t.memory,0x0e000008,2,0x6d6d));
  unsigned n=request(&t,3,0,1);assert(n==9);start(&t,3,0x02000000,0x0d000000,n);drain(&t,&bus);
  start(&t,3,0x0d000000,0x02000100,68);for(unsigned i=0;i<8;i++)assert(hashi_gba_dma_step(&t.io.dma,&bus)==1);
  start(&t,0,0x02001000,0x02001002,1);assert(hashi_gba_dma_step(&t.io.dma,&bus)==1);
  HashiGbaEepromTransfer tr;assert(hashi_gba_eeprom_transfer_info(e,&tr) && tr.state==2 && tr.units_left==60);
  drain(&t,&bus);
  for(unsigned byte=0;byte<8;byte++){unsigned actual=0;for(unsigned bit=0;bit<8;bit++){uint32_t v;assert(hashi_gba_memory_read(t.memory,0x02000100+(4+byte*8+bit)*2,2,&v));actual=(actual<<1)|(v&1);}assert(actual==image[24+byte]);}
  n=request(&t,2,0,0);start(&t,3,0x02000000,0x0d000000,n);for(unsigned i=0;i<4;i++)assert(hashi_gba_dma_step(&t.io.dma,&bus)==1);
  assert(hashi_gba_mmio_write(&t.io,0x040000de,2,0));assert(hashi_gba_eeprom_transfer_info(e,&tr) && tr.state==0);
  const uint8_t data[8]={1,3,5,7,9,11,13,15};n=request(&t,63,data,0);assert(n==73);start(&t,3,0x02000000,0x0d000000,n);drain(&t,&bus);
  uint64_t ready=t.now+HASHI_GBA_EEPROM_WRITE_CYCLES;uint32_t v;assert(hashi_gba_memory_read(t.memory,0x0dffff00,2,&v) && v==0);
  assert(hashi_gba_mmio_advance(&t.io,ready-1));assert(hashi_gba_memory_read(t.memory,0x0dffff00,2,&v) && v==0);
  assert(hashi_gba_mmio_advance(&t.io,ready));assert(hashi_gba_memory_read(t.memory,0x0dffff00,2,&v) && v==1);
  assert(!t.fault);hashi_gba_memory_destroy(t.memory);hashi_gba_mmio_destroy(&t.io);hashi_gba_eeprom_destroy(e);free(rom);
  puts("PASS native host EEPROM DMA3 read/write, DMA0 suspend/resume, MMIO cancel, byte order and busy polling");
}
