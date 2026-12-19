// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_bios.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
static unsigned char memory[1024];
static unsigned writes[5];
static int read_bus(void* user,uint32_t at,unsigned width,uint32_t* value) {
  (void)user; if(at<0x02000000 || at-0x02000000>sizeof memory-width) return 0;
  at-=0x02000000; *value=0;
  for(unsigned i=0;i<width;i++) *value|=(uint32_t)memory[at+i]<<(i*8);
  return 1;
}
static int write_bus(void* user,uint32_t at,unsigned width,uint32_t value) {
  (void)user; if(at<0x02000000 || at-0x02000000>sizeof memory-width) return 0;
  at-=0x02000000; writes[width]++;
  for(unsigned i=0;i<width;i++) memory[at+i]=(unsigned char)(value>>(i*8));
  return 1;
}
int main(void) {
  HashiGbaBiosContract contract=hashi_gba_bios_contract(6);
  assert(contract.native_implemented && contract.result_register_mask==0xb && !contract.undefined_scratch_mask && !contract.timing_qualified && !contract.undocumented_clobbers_qualified);
  contract=hashi_gba_bios_contract(10);assert(contract.result_register_mask==1 && contract.undefined_scratch_mask==0xa);
  contract=hashi_gba_bios_contract(0xe);assert(contract.native_implemented && contract.memory_output && !contract.result_register_mask);
  contract=hashi_gba_bios_contract(0x1f);assert(!contract.native_implemented);
  uint32_t r[16]={0}; HashiGbaBiosBus bus={0,read_bus,write_bus};
  r[0]=(uint32_t)-1234;r[1]=10;r[2]=123;r[4]=456;
  assert(hashi_gba_bios_call(6,r,0)==HASHI_GBA_BIOS_OK);
  assert(r[0]==(uint32_t)-123 && r[1]==(uint32_t)-4 && r[3]==123 && r[2]==123 && r[4]==456);
  r[0]=0x80000000;r[1]=0xffffffff;
  assert(hashi_gba_bios_call(6,r,0)==HASHI_GBA_BIOS_OK && r[0]==0x80000000 && r[3]==0x80000000);
  r[0]=10;r[1]=(uint32_t)-1234;
  assert(hashi_gba_bios_call(7,r,0)==HASHI_GBA_BIOS_OK && r[0]==(uint32_t)-123);
  r[0]=1;r[1]=0;assert(hashi_gba_bios_call(6,r,0)==HASHI_GBA_BIOS_OK && r[0]==1 && r[1]==1 && r[3]==1);
  r[0]=2;r[1]=0;assert(hashi_gba_bios_call(6,r,0)==HASHI_GBA_BIOS_DIVIDE_BY_ZERO && r[0]==2);
  // Documented axes and octants; reference-BIOS differential qualification is
  // deliberately separate from these arithmetic contract checks.
  const int vectors[][3]={{1,0,0},{0,1,0x4000},{-1,0,0x8000},{0,-1,0xc000},
    {1,1,0x2000},{-1,1,0x6000},{-1,-1,0xa000},{1,-1,0xe000},{0,0,0}};
  for(unsigned i=0;i<sizeof vectors/sizeof vectors[0];i++) {
    r[0]=(uint32_t)vectors[i][0];r[1]=(uint32_t)vectors[i][1];
    assert(hashi_gba_bios_call(10,r,0)==HASHI_GBA_BIOS_OK && r[0]==(uint32_t)vectors[i][2]);
  }
  r[0]=0;assert(hashi_gba_bios_call(9,r,0)==HASHI_GBA_BIOS_OK && !r[0]);
  r[0]=0x4000;assert(hashi_gba_bios_call(9,r,0)==HASHI_GBA_BIOS_OK && r[0]==0x2000);
  r[0]=(uint32_t)-0x4000;assert(hashi_gba_bios_call(9,r,0)==HASHI_GBA_BIOS_OK && r[0]==(uint32_t)-0x2000);
  r[0]=0x7fff;r[1]=0xffffffff;assert(hashi_gba_bios_call(10,r,0)==HASHI_GBA_BIOS_OK && r[0]==0x10000);
  uint32_t random=1;
  for(unsigned i=0;i<100000;i++) {
    random=random*1664525u+1013904223u; r[0]=random;
    assert(hashi_gba_bios_call(8,r,0)==HASHI_GBA_BIOS_OK);
    assert((uint64_t)r[0]*r[0]<=random && (uint64_t)(r[0]+1)*(r[0]+1)>random);
  }
  for(unsigned i=0;i<64;i++)memory[i]=(unsigned char)i;
  r[0]=0x02000000;r[1]=0x02000100;r[2]=9;
  assert(hashi_gba_bios_call(0xc,r,&bus)==HASHI_GBA_BIOS_OK);
  assert(!memcmp(memory,memory+256,64) && writes[4]==16);
  r[0]=0x02000000;r[1]=0x02000200;r[2]=(1u<<24)|3;
  assert(hashi_gba_bios_call(0xb,r,&bus)==HASHI_GBA_BIOS_OK);
  for(unsigned i=0;i<6;i++)assert(memory[512+i]==i%2);
  // Real copied Thumb function pointers carry bit0. BIOS block copies align
  // their physical transfers rather than rejecting these source arguments.
  r[0]=0x02000001;r[1]=0x02000101;r[2]=(1u<<26)|8;
  assert(hashi_gba_bios_call(0xb,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory,memory+256,32));
  // Fast copy's first block is read before overlapping stores.
  r[0]=0x02000000;r[1]=0x02000004;r[2]=8;
  assert(hashi_gba_bios_call(0xc,r,&bus)==HASHI_GBA_BIOS_OK);
  for(unsigned i=0;i<32;i++)assert(memory[4+i]==i);
  const unsigned char packed[]={0x10,9,0,0,0x10,'A','B','C',0x30,0x02};
  memcpy(memory,packed,sizeof packed); r[0]=0x02000000;r[1]=0x02000100;
  assert(hashi_gba_bios_call(0x11,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory+256,"ABCABCABC",9));
  memory[1]=6;memory[8]=0;memset(writes,0,sizeof writes);
  assert(hashi_gba_bios_call(0x12,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory+256,"ABCABC",6));
  assert(writes[1]==0 && writes[2]==3);
  memory[4]=0x80;memory[5]=0;memory[6]=0;
  assert(hashi_gba_bios_call(0x11,r,&bus)==HASHI_GBA_BIOS_BAD_ARGUMENT);
  const unsigned char huff8[]={0x28,4,0,0,1,0xc0,'A','B',0,0,0,0x60};
  memcpy(memory,huff8,sizeof huff8);memset(writes,0,sizeof writes);
  assert(hashi_gba_bios_call(0x13,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory+256,"ABBA",4));
  assert(writes[4]==1 && !writes[1] && !writes[2]);
  memory[0]=0x24;memory[6]=1;memory[7]=2;memory[11]=0x66;
  const unsigned char expected4[]={0x21,0x12,0x21,0x12};
  assert(hashi_gba_bios_call(0x13,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory+256,expected4,4));
  memory[5]=0xff;
  assert(hashi_gba_bios_call(0x13,r,&bus)==HASHI_GBA_BIOS_BAD_ARGUMENT);
  const unsigned char rl[]={0x30,8,0,0,0x82,'A',2,'B','C','D'};
  memcpy(memory,rl,sizeof rl);r[0]=0x02000000;r[1]=0x02000100;
  assert(hashi_gba_bios_call(0x14,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory+256,"AAAAABCD",8));
  memset(writes,0,sizeof writes);assert(hashi_gba_bios_call(0x15,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory+256,"AAAAABCD",8));
  assert(writes[2]==4 && !writes[1]);
  const unsigned char diff8[]={0x81,4,0,0,0xfe,3,0xff,4};
  const unsigned char expected8[]={0xfe,1,0,4};memcpy(memory,diff8,sizeof diff8);
  assert(hashi_gba_bios_call(0x16,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory+256,expected8,4));
  memset(writes,0,sizeof writes);assert(hashi_gba_bios_call(0x17,r,&bus)==HASHI_GBA_BIOS_OK && !memcmp(memory+256,expected8,4));
  assert(writes[2]==2 && !writes[1]);
  const unsigned char diff16[]={0x82,4,0,0,0xff,0xff,2,0};memcpy(memory,diff16,sizeof diff16);
  assert(hashi_gba_bios_call(0x18,r,&bus)==HASHI_GBA_BIOS_OK && memory[256]==0xff && memory[257]==0xff && memory[258]==1 && memory[259]==0);
  // 1-bit -> 4-bit pixels, zero values stay zero, ones receive offset 2.
  memory[0]=0xa5;memory[512]=1;memory[513]=0;memory[514]=1;memory[515]=4;
  memory[516]=2;memory[517]=memory[518]=memory[519]=0;r[2]=0x02000200;
  assert(hashi_gba_bios_call(0x10,r,&bus)==HASHI_GBA_BIOS_OK);
  assert(memory[256]==3 && memory[257]==3 && memory[258]==0x30 && memory[259]==0x30);
  memory[519]=0x80;assert(hashi_gba_bios_call(0x10,r,&bus)==HASHI_GBA_BIOS_OK);
  assert(memory[256]==0x23 && memory[257]==0x23 && memory[258]==0x32 && memory[259]==0x32);
  memset(memory,0,sizeof memory);r[0]=0x02000000;r[1]=0x02000100;r[2]=1;
  write_bus(0,r[0],4,20u<<8);write_bus(0,r[0]+4,4,50u<<8);
  write_bus(0,r[0]+8,2,120);write_bus(0,r[0]+10,2,80);
  write_bus(0,r[0]+12,2,256);write_bus(0,r[0]+14,2,512);
  assert(hashi_gba_bios_call(0xe,r,&bus)==HASHI_GBA_BIOS_OK);
  uint32_t value;read_bus(0,r[1],2,&value);assert(value==256);
  read_bus(0,r[1]+6,2,&value);assert(value==512);
  read_bus(0,r[1]+8,4,&value);assert(value==(20u<<8)-256u*120);
  read_bus(0,r[1]+12,4,&value);assert(value==(50u<<8)-512u*80);
  write_bus(0,r[0],2,256);write_bus(0,r[0]+2,2,0xff00);write_bus(0,r[0]+4,2,0x4000);r[3]=8;
  assert(hashi_gba_bios_call(0xf,r,&bus)==HASHI_GBA_BIOS_OK);
  read_bus(0,r[1],2,&value);assert(value==0);
  read_bus(0,r[1]+8,2,&value);assert(value==0xff00);
  read_bus(0,r[1]+16,2,&value);assert(value==0xff00);
  read_bus(0,r[1]+24,2,&value);assert(value==0);
  assert(hashi_gba_bios_call(0xff,r,&bus)==HASHI_GBA_BIOS_UNIMPLEMENTED);
  puts("PASS native BIOS arithmetic/ArcTan2, copy, LZ77/Huffman/RL/diff/bit-unpack and write-width contracts");
}
