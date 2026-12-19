// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_memory.h"
#include <stdlib.h>
#include <string.h>
struct HashiGbaMemory {
  uint8_t ewram[0x40000], iwram[0x8000], vram[0x18000], palette[0x400], oam[0x400];
  const uint8_t* rom; size_t rom_bytes; HashiGbaMemoryDevices devices;
  unsigned display_mode;uint64_t rom_writes_ignored;
  uint64_t generation;HashiGbaGraphicsVersions versions;
};
HashiGbaMemory* hashi_gba_memory_create(const void* rom,size_t bytes,HashiGbaMemoryDevices devices) {
  if(!rom || !bytes || bytes>0x2000000)return NULL;
  HashiGbaMemory* m=calloc(1,sizeof *m);if(!m)return NULL;
  m->rom=rom;m->rom_bytes=bytes;m->devices=devices;return m;
}
void hashi_gba_memory_destroy(HashiGbaMemory* m) {free(m);}
static int width_ok(unsigned width) {return width==1 || width==2 || width==4;}
static uint8_t* storage(HashiGbaMemory* m,uint32_t address) {
  switch(address>>24) {
    case 2:return m->ewram+(address&0x3ffff);
    case 3:return m->iwram+(address&0x7fff);
    case 5:return m->palette+(address&0x3ff);
    case 6:{uint32_t off=address&0x1ffff;if(off>=0x18000)off-=0x8000;return m->vram+off;}
    case 7:return m->oam+(address&0x3ff);
    default:return NULL;
  }
}
int hashi_gba_memory_read(HashiGbaMemory* m,uint32_t address,unsigned width,uint32_t* value) {
  if(!m || !value || !width_ok(width) || (address&(width-1)))return 0;
  uint8_t* p=storage(m,address);
  if(p){*value=0;for(unsigned i=0;i<width;i++)*value|=(uint32_t)p[i]<<(i*8);return 1;}
  if(m->devices.read){int result=m->devices.read(m->devices.user,address,width,value);if(result)return result>0;}
  if(address>=0x08000000 && address<0x0e000000) {
    const uint32_t off=address&0x1ffffff;
    if((uint64_t)off+width>m->rom_bytes)return 0; // explicit unmapped cartridge read; host must supply open-bus behavior
    *value=0;for(unsigned i=0;i<width;i++)*value|=(uint32_t)m->rom[off+i]<<(i*8);return 1;
  }
  return 0; // unsupported devices never silently become zero-filled memory
}
int hashi_gba_memory_write(HashiGbaMemory* m,uint32_t address,unsigned width,uint32_t value) {
  if(!m || !width_ok(width) || (address&(width-1)))return 0;
  const unsigned region=address>>24;
  if(width==1 && region==7)return 1; // OAM ignores byte writes
  if(width==1 && (region==5 || region==6)) {
    if(region==6) {
      uint32_t off=address&0x1ffff;if(off>=0x18000)off-=0x8000;
      if(off>=(m->display_mode>=3?0x14000u:0x10000u))return 1;
    }
    address&=~1u;value=(value&255)*0x101u;width=2;
  }
  uint8_t* p=storage(m,address);
  if(p){
    int changed=0;for(unsigned i=0;i<width;i++)if(p[i]!=(uint8_t)(value>>(i*8)))changed=1;
    for(unsigned i=0;i<width;i++)p[i]=(uint8_t)(value>>(i*8));
    if(changed && region>=5 && region<=7){
      uint64_t epoch=++m->generation;
      if(region==5)m->versions.palette=epoch;
      else if(region==7)m->versions.oam=epoch;
      else m->versions.vram[(size_t)(p-m->vram)/4096]=epoch;
    }
    return 1;
  }
  if(m->devices.write){int result=m->devices.write(m->devices.user,address,width,value);if(result){if(result>0 && address==0x04000000)m->display_mode=value&7;return result>0;}}
  // Cartridge ROM space not claimed by a device: a mask ROM ignores writes (games do write there through stray
  // pointers). PROVISIONAL policy: no GPIO/RTC/flash cartridge is modelled; such carts would need a device here.
  if(address>=0x08000000 && address<0x0e000000){m->rom_writes_ignored++;return 1;}
  return 0;
}
uint64_t hashi_gba_memory_rom_writes_ignored(const HashiGbaMemory* m){return m?m->rom_writes_ignored:0;}
void hashi_gba_memory_reset(HashiGbaMemory* m,unsigned flags) {
  if(!m)return;
  if(flags&1)memset(m->ewram,0,sizeof m->ewram);
  if(flags&2)memset(m->iwram,0,sizeof m->iwram-512);
  if(flags&4){memset(m->palette,0,sizeof m->palette);m->versions.palette=++m->generation;}
  if(flags&8){memset(m->vram,0,sizeof m->vram);uint64_t epoch=++m->generation;for(unsigned i=0;i<24;i++)m->versions.vram[i]=epoch;}
  if(flags&16){memset(m->oam,0,sizeof m->oam);m->versions.oam=++m->generation;}
}
void hashi_gba_memory_display_mode(HashiGbaMemory* m,unsigned mode) {if(m)m->display_mode=mode&7;}
const uint8_t* hashi_gba_memory_vram(const HashiGbaMemory* m){return m?m->vram:NULL;}
const uint8_t* hashi_gba_memory_palette(const HashiGbaMemory* m){return m?m->palette:NULL;}
const uint8_t* hashi_gba_memory_oam(const HashiGbaMemory* m){return m?m->oam:NULL;}
const uint8_t* hashi_gba_memory_ewram(const HashiGbaMemory* m){return m?m->ewram:NULL;}
const uint8_t* hashi_gba_memory_iwram(const HashiGbaMemory* m){return m?m->iwram:NULL;}

const HashiGbaGraphicsVersions* hashi_gba_memory_graphics_versions(const HashiGbaMemory* m){return m?&m->versions:NULL;}

enum { MEM_SNAP_MAGIC=0x314d4152u, MEM_SNAP_BYTES=8+0x40000+0x8000+0x18000+0x400+0x400 };
size_t hashi_gba_memory_snapshot_size(void){return MEM_SNAP_BYTES;}
size_t hashi_gba_memory_snapshot_save(const HashiGbaMemory* m,uint8_t* out,size_t cap){
  if(!m || !out || cap<MEM_SNAP_BYTES)return 0;
  out[0]=(uint8_t)MEM_SNAP_MAGIC;out[1]=(uint8_t)(MEM_SNAP_MAGIC>>8);out[2]=(uint8_t)(MEM_SNAP_MAGIC>>16);out[3]=(uint8_t)(MEM_SNAP_MAGIC>>24);
  out[4]=(uint8_t)m->display_mode;out[5]=out[6]=out[7]=0;
  uint8_t* p=out+8;memcpy(p,m->ewram,0x40000);p+=0x40000;memcpy(p,m->iwram,0x8000);p+=0x8000;memcpy(p,m->vram,0x18000);p+=0x18000;memcpy(p,m->palette,0x400);p+=0x400;memcpy(p,m->oam,0x400);
  return MEM_SNAP_BYTES;
}
int hashi_gba_memory_snapshot_validate(const uint8_t* in,size_t n){
  if(!in || n!=MEM_SNAP_BYTES)return 0;
  const uint32_t magic=(uint32_t)in[0]|(uint32_t)in[1]<<8|(uint32_t)in[2]<<16|(uint32_t)in[3]<<24;
  return magic==MEM_SNAP_MAGIC && in[4]<=7 && !in[5] && !in[6] && !in[7];
}
int hashi_gba_memory_snapshot_load(HashiGbaMemory* m,const uint8_t* in,size_t n){
  if(!m || !hashi_gba_memory_snapshot_validate(in,n))return 0;
  m->display_mode=in[4];const uint8_t* p=in+8;memcpy(m->ewram,p,0x40000);p+=0x40000;memcpy(m->iwram,p,0x8000);p+=0x8000;memcpy(m->vram,p,0x18000);p+=0x18000;memcpy(m->palette,p,0x400);p+=0x400;memcpy(m->oam,p,0x400);
  const uint64_t epoch=++m->generation;for(unsigned i=0;i<24;i++)m->versions.vram[i]=epoch;m->versions.palette=epoch;m->versions.oam=epoch;
  return 1;
}
