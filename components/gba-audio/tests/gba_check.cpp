// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_audio.h"
#include <cassert>
#include <array>
#include <vector>
#include <cstdio>
struct Capture { std::vector<int16_t> samples; unsigned rate=0;unsigned dma[2]={}; };
static void output(void* p,const int16_t* s,size_t frames,unsigned rate) {auto& c=*static_cast<Capture*>(p);c.rate=rate;c.samples.insert(c.samples.end(),s,s+frames*2);}
static void dma(void* p,unsigned channel,uint64_t) {++static_cast<Capture*>(p)->dma[channel];}
static hashi_gba_audio_context* make(Capture& c) {hashi_gba_audio_config config{&c,output,dma};return hashi_gba_audio_create(&config);}
int main() {
  Capture a,b;auto* x=make(a);auto* y=make(b);assert(x && y);
  for(auto* c:{x,y}) {
    assert(hashi_gba_audio_write16(c,0,0x84,0x80)==HASHI_GBA_AUDIO_OK);
    assert(hashi_gba_audio_write16(c,0,0x82,0x0304)==HASHI_GBA_AUDIO_OK);
    assert(hashi_gba_audio_push(c,0,0,0x807f0201,4)==HASHI_GBA_AUDIO_OK);
    assert(hashi_gba_audio_timer(c,0,0)==HASHI_GBA_AUDIO_OK);
  }
  assert(hashi_gba_audio_advance(x,512)==HASHI_GBA_AUDIO_OK);
  assert(a.samples.size()==2 && a.samples[0]==256 && a.samples[1]==256 && a.rate==32768);
  assert(hashi_gba_audio_advance(y,13)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_advance(y,500)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_advance(y,512)==HASHI_GBA_AUDIO_OK);
  assert(a.samples==b.samples);
  std::vector<uint8_t> state(hashi_gba_audio_state_size());assert(hashi_gba_audio_state_size()==state.size());
  assert(hashi_gba_audio_save(x,state.data(),state.size())==state.size());
  for(auto* c:{x,y}) {assert(hashi_gba_audio_timer(c,513,0)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_advance(c,1024)==HASHI_GBA_AUDIO_OK);}
  assert(a.samples==b.samples && a.samples[2]==512);
  const auto expected=a.samples;
  assert(hashi_gba_audio_load(x,state.data(),state.size()));a.samples.resize(2);
  assert(hashi_gba_audio_timer(x,513,0)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_advance(x,1024)==HASHI_GBA_AUDIO_OK);
  assert(a.samples==expected);
  auto corrupt=state;corrupt[30]=32;assert(!hashi_gba_audio_load(x,corrupt.data(),corrupt.size()));
  assert(hashi_gba_audio_advance(x,1)==HASHI_GBA_AUDIO_TIME_REVERSED);
  assert(hashi_gba_audio_write16(x,1024,0x63,0xffff)==HASHI_GBA_AUDIO_UNSUPPORTED);
  assert(hashi_gba_audio_timer(x,1025,0)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_advance(x,1536)==HASHI_GBA_AUDIO_OK);assert(a.samples.back()==32512);
  assert(hashi_gba_audio_timer(x,1537,0)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_advance(x,2048)==HASHI_GBA_AUDIO_OK);assert(a.samples.back()==-32768);
  assert(hashi_gba_audio_write16(x,2048,0x82,0x0b04)==HASHI_GBA_AUDIO_OK); // reset channel A
  assert(hashi_gba_audio_advance(x,2560)==HASHI_GBA_AUDIO_OK);assert(a.samples.back()==0);
  uint16_t reg;
  assert(hashi_gba_audio_read16(x,2560,0x84,&reg)==HASHI_GBA_AUDIO_OK && reg==0x80);
  assert(hashi_gba_audio_write16(x,2560,0x60,0)==HASHI_GBA_AUDIO_OK);
  assert(hashi_gba_audio_write16(x,2560,0x62,0xf000)==HASHI_GBA_AUDIO_OK);
  assert(a.dma[0]>=4 && a.dma[1]>=4);
  hashi_gba_audio_destroy(x);hashi_gba_audio_destroy(y);
  puts("PASS Hashi GBA audio Direct Sound: stereo, signed PCM, clock chunking, reset, DMA requests, portable state");
}
