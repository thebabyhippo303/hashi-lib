// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_audio.h"
#include <cassert>
#include <cinttypes>
#include <cstdio>
#include <vector>
struct Capture{uint64_t hash=0xcbf29ce484222325ull,frames=0;};
static void byte(Capture& c,unsigned value){c.hash=(c.hash^uint8_t(value))*0x100000001b3ull;}
static void output(void* user,const int16_t* pcm,size_t frames,unsigned rate){auto& c=*static_cast<Capture*>(user);for(size_t i=0;i<frames;i++){for(unsigned j=0;j<2;j++){uint16_t value=uint16_t(pcm[i*2+j]);byte(c,value);byte(c,value>>8);}for(unsigned j=0;j<4;j++)byte(c,rate>>(j*8));}c.frames+=frames;}
int main(){
  Capture capture;hashi_gba_audio_config cfg{&capture,output,nullptr};auto* c=hashi_gba_audio_create(&cfg);assert(c);
  auto write=[&](uint64_t t,unsigned reg,uint16_t value){assert(hashi_gba_audio_write16(c,t,reg,value)==HASHI_GBA_AUDIO_OK);};
  write(0,0x84,0x80);write(0,0x82,0xfb0e);write(0,0x80,0xff77);
  write(0,0x60,0x12);write(0,0x62,0xa180);write(0,0x64,0x8000|400);
  write(0,0x68,0x79c0);write(0,0x6c,0x8000|1440);
  for(unsigned bank=0;bank<2;bank++){write(0,0x70,uint16_t(bank*64));for(unsigned i=0;i<8;i++)write(0,0x90+i*2,uint16_t(0x1357+i*0x117+bank*0x321));}
  write(0,0x70,0xa0);write(0,0x72,0x2000);write(0,0x74,0x8000|1900);
  write(0,0x78,0xf200);write(0,0x7c,0x8023);
  uint32_t random=1;
  for(unsigned i=0;i<4096;i++){
    uint64_t before=uint64_t(i)*256,t=before+256;
    if(!(i&3)){random=random*1664525u+1013904223u;assert(hashi_gba_audio_push(c,before,0,random,4)==HASHI_GBA_AUDIO_OK);}
    if(!(i&7)){random=random*1664525u+1013904223u;assert(hashi_gba_audio_push(c,before,1,random,4)==HASHI_GBA_AUDIO_OK);}
    assert(hashi_gba_audio_timer(c,t,0)==HASHI_GBA_AUDIO_OK);if(i&1)assert(hashi_gba_audio_timer(c,t,1)==HASHI_GBA_AUDIO_OK);
    if(i==1024)write(t,0x6c,0x8000|1700);
    if(i==2048){std::vector<uint8_t> state(hashi_gba_audio_state_size());assert(hashi_gba_audio_save(c,state.data(),state.size())==state.size());assert(hashi_gba_audio_load(c,state.data(),state.size()));}
    if(i==3072)write(t,0x88,0x4200);
  }
  std::vector<uint8_t> state(hashi_gba_audio_state_size());assert(hashi_gba_audio_save(c,state.data(),state.size())==state.size());for(auto b:state)byte(capture,b);
  printf("GBA_AUDIO_DETERMINISM frames=%" PRIu64 " hash=%016" PRIx64 " state=%zu\n",capture.frames,capture.hash,state.size());hashi_gba_audio_destroy(c);
}
