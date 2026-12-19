// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_audio.h"
#include "gba_psg.h"
#include <cassert>
#include <vector>
#include <cstdio>
struct Capture{std::vector<int16_t> pcm;};
static void output(void* p,const int16_t* pcm,size_t frames,unsigned rate){assert(rate==32768);auto& c=*static_cast<Capture*>(p);c.pcm.insert(c.pcm.end(),pcm,pcm+frames*2);}
int main(){
  Capture a,b;hashi_gba_audio_config ca{&a,output,nullptr},cb{&b,output,nullptr};auto* x=hashi_gba_audio_create(&ca);auto* y=hashi_gba_audio_create(&cb);assert(x&&y);
  assert(hashi_gba_audio_write16(x,0,0x84,0x80)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_write16(x,0,0x82,2)==HASHI_GBA_AUDIO_OK);
  assert(hashi_gba_audio_write16(x,0,0x80,0x1177)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_write16(x,0,0x62,0xf080)==HASHI_GBA_AUDIO_OK);
  assert(hashi_gba_audio_write16(x,0,0x64,0x8000|2040)==HASHI_GBA_AUDIO_OK);uint16_t flags;
  assert(hashi_gba_audio_read16(x,0,0x84,&flags)==HASHI_GBA_AUDIO_OK && flags==0x81);
  assert(hashi_gba_audio_advance(x,1024)==HASHI_GBA_AUDIO_OK && a.pcm.size()==4);
  assert(a.pcm[0]==-7680 && a.pcm[1]==-7680 && a.pcm[2]==7680 && a.pcm[3]==7680);
  std::vector<uint8_t> state(hashi_gba_audio_state_size());assert(hashi_gba_audio_save(x,state.data(),state.size())==state.size());assert(hashi_gba_audio_load(y,state.data(),state.size()));
  a.pcm.clear();assert(hashi_gba_audio_advance(x,4096)==HASHI_GBA_AUDIO_OK);for(unsigned t=1025;t<=4096;t++)assert(hashi_gba_audio_advance(y,t)==HASHI_GBA_AUDIO_OK);assert(a.pcm==b.pcm);
  assert(hashi_gba_audio_write16(x,4096,0x84,0)==HASHI_GBA_AUDIO_OK);assert(hashi_gba_audio_read16(x,4096,0x84,&flags)==HASHI_GBA_AUDIO_OK && flags==0);
  HashiGbaPsg p;p.write(0x62,0xf03f,true);p.write(0x64,0xc000,true);assert(p.channel[0].length==1);
  p.write(0x62,0x0800,true,0xff00);assert(p.channel[0].length==1);p.advance(32768);assert(!(p.active_mask()&1));
  p.reset(0);p.write(0x60,1,true);p.write(0x62,0xf000,true);p.write(0x64,0x8000|2000,true);assert(!(p.active_mask()&1)); // initial sweep overflow
  p.reset(0);p.write(0x70,0x40,true);p.write(0x90,0x4321,true);p.write(0x70,0,true);p.write(0x90,0x8765,true);
  uint16_t wave;p.read(0x90,wave);assert(wave==0x8765);p.write(0x70,0x40,true);p.read(0x90,wave);assert(wave==0x4321);
  HashiGbaPsg n1,n2;for(auto* n:{&n1,&n2}){n->write(0x78,0xf000,true);n->write(0x7c,0x8000,true);}
  n1.advance(4096);for(unsigned t=32;t<=4096;t+=32)n2.advance(t);assert(n1.channel[3].phase==n2.channel[3].phase && n1.channel[3].phase!=0x7fff);
  assert(p.valid() && n1.valid() && n2.valid());hashi_gba_audio_destroy(x);hashi_gba_audio_destroy(y);
  puts("PASS native PSG stereo square pitch, active state, save/chunk determinism, length byte masks, sweep, wave banks and noise progression");
}
