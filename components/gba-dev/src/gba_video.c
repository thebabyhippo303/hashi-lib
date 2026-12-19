// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_video.h"
#include <string.h>
static uint16_t get(const HashiGbaVideo* v,unsigned o){return v->io[o]|(uint16_t)v->io[o+1]<<8;}
static void put(HashiGbaVideo* v,unsigned o,uint16_t x){v->io[o]=(uint8_t)x;v->io[o+1]=(uint8_t)(x>>8);}
void hashi_gba_video_init(HashiGbaVideo* v){if(v){memset(v,0,sizeof *v);put(v,0,0x80);put(v,4,4);}}
void hashi_gba_video_force_blank(HashiGbaVideo* v){if(v)put(v,0,0x80);}
int hashi_gba_video_read(const HashiGbaVideo* v,unsigned o,uint16_t* out){
  if(!v || !out || (o&1))return 0;
  if(o<=0xe || o==0x48 || o==0x4a || o==0x50 || o==0x52){*out=get(v,o);return 1;}
  return 0; // write-only/unmapped reads require host's qualified open-bus policy
}
uint16_t hashi_gba_video_position(HashiGbaVideo* v,unsigned line,int hblank,int vblank){
  if(!v || line>=228)return 0;
  const uint16_t old=get(v,4);uint16_t state=(uint16_t)((old&~7u)|(hblank?2:0)|(vblank?1:0));
  if(line==(old>>8))state|=4;
  put(v,6,(uint16_t)line);put(v,4,state);
  const unsigned rises=(state&~old)&7;
  return (uint16_t)(rises&((state>>3)&7));
}
int hashi_gba_video_write(HashiGbaVideo* v,unsigned o,uint16_t value,uint16_t mask,uint16_t* irq){
  if(!v || !irq || (o&1) || o>=0x60)return 0;
  *irq=0;uint16_t writable=0xffff;
  if(o==6)return 1;
  if(o==2)writable=1;
  else if(o==4)writable=0xff38;
  else if(o==8 || o==10)writable=0xdfcf;
  else if(o==12 || o==14)writable=0xffcf;
  else if(o>=0x10 && o<=0x1e)writable=0x1ff;
  else if(o==0x2a || o==0x2e || o==0x3a || o==0x3e)writable=0x0fff;
  else if(o==0x48 || o==0x4a)writable=0x3f3f;
  else if(o==0x50)writable=0x3fff;
  else if(o==0x52)writable=0x1f1f;
  else if(o==0x54)writable=0x1f;
  else if(o==0x4e || o>=0x56)return 1;
  const uint16_t old=get(v,o);mask&=writable;put(v,o,(uint16_t)((old&~mask)|(value&mask)));
  if(o==4)*irq=hashi_gba_video_position(v,get(v,6),(old&2)!=0,(old&1)!=0);
  return 1;
}
