// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Native Direct Sound/PWM, based on GBATEK register contracts. PSG and analog
// filtering remain unqualified; unsupported writes are reported, never emulated.
#include "hashi/gba_audio.h"
#include "gba_psg.h"
#include <algorithm>
#include <cstring>
#include <new>
struct hashi_gba_audio_channel { uint8_t data[32]{}; unsigned head=0,count=0; int sample=0; };
struct hashi_gba_audio_context {
  hashi_gba_audio_config config{};
  HashiGbaPsg psg;
  hashi_gba_audio_channel channel[2];
  uint64_t cycle=0, next_pwm=512;
  uint16_t control=0, bias=0x200;
  bool enabled=false;
};
static unsigned period(const hashi_gba_audio_context* c) { return 512u >> (c->bias>>14); }
static int16_t mix(const hashi_gba_audio_context* c, bool left) {
  int value=c->bias&0x3fe;
  if(c->enabled) for(unsigned ch=0;ch<2;++ch) {
    const unsigned route=8+ch*4+(left?1:0);
    if(c->control&(1u<<route)) value+=c->channel[ch].sample*((c->control&(1u<<(2+ch)))?4:2);
  }
  if(c->enabled)value+=c->psg.mix(left,c->control&3);
  value=std::clamp(value,0,1023);
  value&=~((1<<(1+(c->bias>>14)))-1);
  return int16_t((value-512)*64);
}
hashi_gba_audio_context* hashi_gba_audio_create(const hashi_gba_audio_config* config) {
  if(!config) return nullptr;
  auto* c=new(std::nothrow) hashi_gba_audio_context;
  if(c)c->config=*config;
  return c;
}
void hashi_gba_audio_destroy(hashi_gba_audio_context* c) { delete c; }
hashi_gba_audio_result hashi_gba_audio_advance(hashi_gba_audio_context* c,uint64_t cycle) {
  if(!c || cycle>UINT64_MAX-32768) return HASHI_GBA_AUDIO_BAD_ARGUMENT;
  if(cycle<c->cycle)return HASHI_GBA_AUDIO_TIME_REVERSED;
  int16_t samples[512];size_t count=0;
  while(c->next_pwm<=cycle) {
    c->psg.advance(c->next_pwm);
    samples[count*2]=mix(c,true);samples[count*2+1]=mix(c,false);++count;
    c->next_pwm+=period(c);
    if(count==256) { if(c->config.samples)c->config.samples(c->config.user,samples,count,16777216u/period(c));count=0; }
  }
  c->psg.advance(cycle);c->cycle=cycle;
  if(count && c->config.samples)c->config.samples(c->config.user,samples,count,16777216u/period(c));
  return HASHI_GBA_AUDIO_OK;
}
hashi_gba_audio_result hashi_gba_audio_read16(hashi_gba_audio_context* c,uint64_t cycle,unsigned offset,uint16_t* value) {
  if(!c || !value)return HASHI_GBA_AUDIO_BAD_ARGUMENT;
  const auto result=hashi_gba_audio_advance(c,cycle);if(result!=HASHI_GBA_AUDIO_OK)return result;
  if(offset==0x82)*value=c->control;
  else if(offset==0x84)*value=c->enabled?uint16_t(0x80|c->psg.active_mask()):0;
  else if(offset==0x88)*value=c->bias;
  else if(!c->psg.read(offset,*value))return HASHI_GBA_AUDIO_UNSUPPORTED;
  return HASHI_GBA_AUDIO_OK;
}
hashi_gba_audio_result hashi_gba_audio_write16(hashi_gba_audio_context* c,uint64_t cycle,unsigned offset,uint16_t value) {return hashi_gba_audio_write_masked(c,cycle,offset,value,0xffff);}
hashi_gba_audio_result hashi_gba_audio_write_masked(hashi_gba_audio_context* c,uint64_t cycle,unsigned offset,uint16_t value,uint16_t mask) {
  if(!c)return HASHI_GBA_AUDIO_BAD_ARGUMENT;
  const auto result=hashi_gba_audio_advance(c,cycle);if(result!=HASHI_GBA_AUDIO_OK)return result;
  if(offset==0x82) {
    value=(c->control&~mask)|(value&mask);
    for(unsigned ch=0;ch<2;++ch) if((value&mask)&(1u<<(11+ch*4)))c->channel[ch]=hashi_gba_audio_channel{};
    c->control=value&0x770f;
  } else if(offset==0x84){value=((c->enabled?0x80:0)&~mask)|(value&mask);bool enabled=(value&0x80)!=0;if(!enabled)c->psg.reset(cycle);c->enabled=enabled;}
  else if(offset==0x88){value=(c->bias&~mask)|(value&mask);const unsigned old=period(c);c->bias=value&0xc3fe;if(old!=period(c))c->next_pwm=cycle+period(c);}
  else if(!c->psg.write(offset,value,c->enabled,mask))return HASHI_GBA_AUDIO_UNSUPPORTED;
  return HASHI_GBA_AUDIO_OK;
}
hashi_gba_audio_result hashi_gba_audio_push(hashi_gba_audio_context* c,uint64_t cycle,unsigned channel,uint32_t data,unsigned bytes) {
  if(!c || channel>1 || (bytes!=1 && bytes!=2 && bytes!=4))return HASHI_GBA_AUDIO_BAD_ARGUMENT;
  auto result=hashi_gba_audio_advance(c,cycle);if(result!=HASHI_GBA_AUDIO_OK)return result;
  auto& q=c->channel[channel];
  for(unsigned i=0;i<bytes;++i) if(q.count<32) {q.data[(q.head+q.count)&31]=uint8_t(data>>(i*8));++q.count;}
  return HASHI_GBA_AUDIO_OK;
}
hashi_gba_audio_result hashi_gba_audio_timer(hashi_gba_audio_context* c,uint64_t cycle,unsigned timer) {
  if(!c || timer>1)return HASHI_GBA_AUDIO_BAD_ARGUMENT;
  auto result=hashi_gba_audio_advance(c,cycle);if(result!=HASHI_GBA_AUDIO_OK || !c->enabled)return result;
  for(unsigned ch=0;ch<2;++ch) if(((c->control>>(10+ch*4))&1)==timer) {
    auto& q=c->channel[ch];
    if(q.count) {const unsigned v=q.data[q.head];q.sample=v<128?int(v):int(v)-256;q.head=(q.head+1)&31;--q.count;}
    else q.sample=0;
    if(q.count<=16 && c->config.request_dma)c->config.request_dma(c->config.user,ch,cycle);
  }
  return HASHI_GBA_AUDIO_OK;
}
static void put(uint8_t*& p,uint64_t value,unsigned bytes) {while(bytes--){*p++=uint8_t(value);value>>=8;}}
static uint64_t get(const uint8_t*& p,unsigned bytes) {uint64_t value=0;for(unsigned i=0;i<bytes;i++)value|=uint64_t(*p++)<<(8*i);return value;}
size_t hashi_gba_audio_state_size(void) {return 537;}
size_t hashi_gba_audio_save(const hashi_gba_audio_context* c,void* data,size_t capacity) {
  if(!c || !data || capacity<hashi_gba_audio_state_size())return 0;
  auto* p=static_cast<uint8_t*>(data);put(p,0x3141474e,4);put(p,2,4);
  put(p,c->cycle,8);put(p,c->next_pwm,8);put(p,c->control,2);put(p,c->bias,2);put(p,c->enabled,2);
  for(const auto& q:c->channel){put(p,q.head,1);put(p,q.count,1);put(p,uint8_t(q.sample),1);put(p,0,1);for(auto b:q.data)put(p,b,1);}
  put(p,c->psg.now,8);put(p,c->psg.next_sequence,8);put(p,c->psg.sequence,1);
  for(auto r:c->psg.registers)put(p,r,2);
  for(auto w:c->psg.wave)put(p,w,1);
  for(const auto& ch:c->psg.channel){put(p,ch.next,8);
#define NA_SAVE(n) put(p,ch.n,4);
    HASHI_GBA_AUDIO_PSG_FIELDS(NA_SAVE)
#undef NA_SAVE
  }
  return size_t(p-static_cast<uint8_t*>(data));
}
int hashi_gba_audio_load(hashi_gba_audio_context* c,const void* data,size_t bytes) {
  if(!c || !data || bytes!=hashi_gba_audio_state_size())return 0;
  const auto* p=static_cast<const uint8_t*>(data);
  if(get(p,4)!=0x3141474e || get(p,4)!=2)return 0;
  hashi_gba_audio_context next;next.config=c->config;
  next.cycle=get(p,8);next.next_pwm=get(p,8);next.control=uint16_t(get(p,2));next.bias=uint16_t(get(p,2));
  const auto enabled=get(p,2);if(enabled>1)return 0;next.enabled=enabled!=0;
  for(auto& q:next.channel){q.head=unsigned(get(p,1));q.count=unsigned(get(p,1));unsigned v=unsigned(get(p,1));q.sample=v<128?int(v):int(v)-256;
    if(get(p,1) || q.head>=32 || q.count>32)return 0;
    for(auto& b:q.data)b=uint8_t(get(p,1));}
  next.psg.now=get(p,8);next.psg.next_sequence=get(p,8);next.psg.sequence=uint8_t(get(p,1));
  for(auto& r:next.psg.registers)r=uint16_t(get(p,2));
  for(auto& w:next.psg.wave)w=uint8_t(get(p,1));
  for(auto& ch:next.psg.channel){ch.next=get(p,8);
#define NA_LOAD(n) ch.n=uint32_t(get(p,4));
    HASHI_GBA_AUDIO_PSG_FIELDS(NA_LOAD)
#undef NA_LOAD
  }
  if(next.psg.now!=next.cycle || !next.psg.valid())return 0;
  if((next.control&~0x770f) || (next.bias&~0xc3fe) || next.next_pwm<=next.cycle || next.next_pwm-next.cycle>512 || next.cycle>UINT64_MAX-32768)return 0;
  *c=next;return 1;
}
