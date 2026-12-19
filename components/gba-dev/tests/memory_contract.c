// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_memory.h"
#include <assert.h>
#include <stdio.h>
static int device_read(void* user,uint32_t address,unsigned width,uint32_t* value) {
  (void)user;(void)width;
  if(address==0x04000130){*value=0x3ff;return 1;}return 0;
}
int main(void) {
  const uint8_t rom[4]={1,2,3,4};HashiGbaMemoryDevices devices={0,device_read,0};
  HashiGbaMemory* m=hashi_gba_memory_create(rom,sizeof rom,devices);assert(m);uint32_t v;
  assert(hashi_gba_memory_write(m,0x02000000,4,0x12345678));
  assert(hashi_gba_memory_read(m,0x02040000,4,&v) && v==0x12345678);
  assert(hashi_gba_memory_write(m,0x03007ffc,4,0xaabbccdd));
  assert(hashi_gba_memory_read(m,0x0300fffc,4,&v) && v==0xaabbccdd);
  assert(hashi_gba_memory_write(m,0x05000001,1,0xab));
  assert(hashi_gba_memory_read(m,0x05000400,2,&v) && v==0xabab);
  assert(hashi_gba_memory_write(m,0x06010000,2,0x4321));
  assert(hashi_gba_memory_read(m,0x06018000,2,&v) && v==0x4321);
  assert(hashi_gba_memory_write(m,0x06010000,1,0xff));
  assert(hashi_gba_memory_read(m,0x06010000,2,&v) && v==0x4321);
  hashi_gba_memory_display_mode(m,3);
  assert(hashi_gba_memory_write(m,0x06010000,1,0xff));
  assert(hashi_gba_memory_read(m,0x06010000,2,&v) && v==0xffff);
  assert(hashi_gba_memory_write(m,0x07000000,2,0x12ab));
  assert(hashi_gba_memory_write(m,0x07000000,1,0xff));
  assert(hashi_gba_memory_read(m,0x07000400,2,&v) && v==0x12ab);
  assert(hashi_gba_memory_read(m,0x08000000,4,&v) && v==0x04030201);
  assert(hashi_gba_memory_read(m,0x0c000000,4,&v) && v==0x04030201);
  assert(hashi_gba_memory_read(m,0x04000130,2,&v) && v==0x3ff);
  assert(!hashi_gba_memory_read(m,0x04000300,1,&v));
  assert(!hashi_gba_memory_read(m,0x08000002,4,&v));
  assert(!hashi_gba_memory_read(m,0x08000004,4,&v));
  assert(!hashi_gba_memory_write(m,0x02000000,3,1));
  assert(hashi_gba_memory_rom_writes_ignored(m)==0 && hashi_gba_memory_write(m,0x08000000,2,0x1234) && hashi_gba_memory_write(m,0x0dfffffe,1,1) && hashi_gba_memory_rom_writes_ignored(m)==2); // mask ROM ignores writes
  assert(hashi_gba_memory_read(m,0x08000000,4,&v) && v==0x04030201); // and nothing changed
  assert(!hashi_gba_memory_write(m,0x0e000000,1,1)); // SRAM/flash space is still unsupported
  const HashiGbaGraphicsVersions* versions=hashi_gba_memory_graphics_versions(m);
  const uint64_t prior=versions->vram[16];
  assert(hashi_gba_memory_write(m,0x06018000,2,0xffff));assert(versions->vram[16]==prior); // same mirrored data is not dirty
  assert(hashi_gba_memory_write(m,0x06018000,2,0x1234));assert(versions->vram[16]>prior);
  const uint64_t untouched=versions->vram[15];
  assert(hashi_gba_memory_write(m,0x06010002,2,0xabcd));assert(versions->vram[15]==untouched);
  hashi_gba_memory_reset(m,8);for(unsigned i=0;i<24;i++)assert(versions->vram[i]==versions->vram[0]);
  hashi_gba_memory_destroy(m);puts("PASS native GBA memory regions, mirrors, palette/VRAM/OAM write semantics and device delegation");
}
