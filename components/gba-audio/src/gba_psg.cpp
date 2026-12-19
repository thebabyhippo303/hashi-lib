// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Native GBA PSG: native square/wave/noise generators and envelope/length
// sequencing. Hardware corner cases still require reference qualification.
#include "gba_psg.h"
#include <algorithm>
#include <cstring>
void HashiGbaPsg::reset(uint64_t cycle){uint8_t saved[32];memcpy(saved,wave,32);*this=HashiGbaPsg{};memcpy(wave,saved,32);now=cycle;next_sequence=cycle+32768;}
unsigned HashiGbaPsg::period(unsigned index)const{
  if(index<2)return 16*(2048-channel[index].frequency);
  if(index==2)return 8*(2048-channel[index].frequency);
  return channel[3].noise_period?channel[3].noise_period:32;
}
void HashiGbaPsg::trigger(unsigned i){
  auto& c=channel[i];c.active=c.dac;c.next=now+period(i);c.phase=i==3?0x7fff:0;
  if(!c.length)c.length=i==2?256:64;
  if(i!=2){unsigned reg=i==0?1:i==1?4:12;unsigned env=registers[reg]>>8;c.volume=env>>4;c.envelope_period=env&7;c.envelope_up=(env>>3)&1;c.envelope_clock=c.envelope_period?c.envelope_period:8;}
  if(i==0){unsigned sweep=registers[0];c.sweep_shadow=c.frequency;c.sweep_period=(sweep>>4)&7;c.sweep_clock=c.sweep_period?c.sweep_period:8;c.sweep_shift=sweep&7;c.sweep_down=(sweep>>3)&1;c.sweep_enabled=(c.sweep_period||c.sweep_shift);c.sweep_used=0;
    if(c.sweep_shift && !c.sweep_down && c.frequency+(c.frequency>>c.sweep_shift)>2047)c.active=0;}
}
bool HashiGbaPsg::write(unsigned offset,uint16_t value,bool master,uint16_t mask){
  if(offset>=0x90 && offset<=0x9e && !(offset&1)){
    unsigned bank=(registers[8]>>6)&1;if(channel[2].active && (registers[8]&0x20))bank^=(channel[2].phase>>5)&1;
    unsigned at=(bank^1)*16+offset-0x90;if(mask&255)wave[at]=uint8_t(value);if(mask&0xff00)wave[at+1]=uint8_t(value>>8);return true;
  }
  if(offset<0x60 || offset>0x80 || (offset&1))return false;
  if(!master)return true;
  unsigned index=(offset-0x60)/2;value=(registers[index]&~mask)|(value&mask);
  if(offset==0x66 || offset==0x6a || offset==0x6e || offset==0x76 || offset==0x7a || offset==0x7e)return true;
  if(offset==0x60){value&=0x7f;if(channel[0].sweep_used && !(value&8))channel[0].active=0;registers[index]=value;channel[0].sweep_period=(value>>4)&7;channel[0].sweep_shift=value&7;channel[0].sweep_down=(value>>3)&1;return true;}
  if(offset==0x62 || offset==0x68 || offset==0x78){unsigned i=offset==0x62?0:offset==0x68?1:3;auto& c=channel[i];registers[index]=value;if(mask&63)c.length=64-(value&63);if(mask&0xc0)c.duty=(value>>6)&3;c.dac=(value&0xf800)!=0;if(!c.dac)c.active=0;c.envelope_period=(value>>8)&7;c.envelope_up=(value>>11)&1;return true;}
  if(offset==0x70){registers[index]=value&0xe0;channel[2].dac=(value&0x80)!=0;if(!channel[2].dac)channel[2].active=0;return true;}
  if(offset==0x72){registers[index]=value&0xe0ff;if(mask&255)channel[2].length=256-(value&255);return true;}
  if(offset==0x64 || offset==0x6c || offset==0x74 || offset==0x7c){unsigned i=offset==0x64?0:offset==0x6c?1:offset==0x74?2:3;auto& c=channel[i];registers[index]=value&(i==3?0x40ff:0x47ff);c.length_on=(value>>14)&1;
    if(i<3)c.frequency=value&2047;else{static const unsigned divisors[8]={32,64,128,192,256,320,384,448};c.noise_width=(value>>3)&1;c.noise_period=divisors[value&7]<<((value>>4)&15);}
    if((mask&value)&0x8000)trigger(i);
    return true;}
  if(offset==0x80){registers[index]=value&0xff77;return true;}
  return false;
}
bool HashiGbaPsg::read(unsigned offset,uint16_t& value)const{
  if(offset>=0x90 && offset<=0x9e && !(offset&1)){unsigned bank=(registers[8]>>6)&1;if(channel[2].active && (registers[8]&0x20))bank^=(channel[2].phase>>5)&1;unsigned at=(bank^1)*16+offset-0x90;value=wave[at]|uint16_t(wave[at+1])<<8;return true;}
  if(offset<0x60 || offset>0x80 || (offset&1))return false;
  static const uint16_t masks[17]={0x7f,0xffc0,0x4000,0,0xffc0,0,0x4000,0,0xe0,0xe000,0x4000,0,0xff00,0,0x40ff,0,0xff77};
  value=registers[(offset-0x60)/2]&masks[(offset-0x60)/2];return true;
}
void HashiGbaPsg::sequence_tick(){
  if(!(sequence&1))for(auto& c:channel)if(c.length_on && c.length && !--c.length)c.active=0;
  if(sequence==2 || sequence==6){auto& c=channel[0];if(c.sweep_clock)--c.sweep_clock;if(!c.sweep_clock){c.sweep_clock=c.sweep_period?c.sweep_period:8;
    if(c.sweep_enabled && c.sweep_period && c.sweep_shift){unsigned delta=c.sweep_shadow>>c.sweep_shift;unsigned value=c.sweep_down?c.sweep_shadow-delta:c.sweep_shadow+delta;
      if(value>2047)c.active=0;else{c.frequency=c.sweep_shadow=value;c.sweep_used|=c.sweep_down;if(!c.sweep_down && value+(value>>c.sweep_shift)>2047)c.active=0;}}}}
  if(sequence==7)for(unsigned i:{0u,1u,3u}){auto& c=channel[i];if(c.envelope_period && c.active){if(c.envelope_clock)--c.envelope_clock;if(!c.envelope_clock){c.envelope_clock=c.envelope_period;if(c.envelope_up && c.volume<15)++c.volume;else if(!c.envelope_up && c.volume)--c.volume;}}}
  sequence=(sequence+1)&7;
}
void HashiGbaPsg::advance(uint64_t until){
  while(now<until){uint64_t next=std::min(until,next_sequence);for(const auto& c:channel)if(c.active)next=std::min(next,c.next);now=next;
    for(unsigned i=0;i<4;i++){auto& c=channel[i];if(c.active && c.next==now){if(i<2)c.phase=(c.phase+1)&7;else if(i==2)c.phase=(c.phase+1)&((registers[8]&0x20)?63:31);else{unsigned feedback=(c.phase^(c.phase>>1))&1;c.phase=(c.phase>>1)|(feedback<<14);if(c.noise_width)c.phase=(c.phase&~0x40u)|(feedback<<6);}c.next+=period(i);}}
    if(next_sequence==now){sequence_tick();next_sequence+=32768;}
  }
}
int HashiGbaPsg::mix(bool left,unsigned ratio)const{
  if(ratio>2)return 0;
  const unsigned routing=registers[16];int sum=0;
  static const unsigned duty[4]={0x01,0x81,0x87,0x7e};
  for(unsigned i=0;i<4;i++){const auto& c=channel[i];if(!c.active || !c.dac || !(routing&(1u<<(8+i+(left?4:0)))))continue;
    int value=0;if(i<2)value=(duty[c.duty]&(1u<<(7-c.phase)))?int(c.volume):-int(c.volume);
    else if(i==2){unsigned bank=((registers[8]>>6)&1)^((registers[8]&0x20)?((c.phase>>5)&1):0);unsigned byte=wave[bank*16+(c.phase&31)/2];int nibble=(c.phase&1)?int(byte&15):int(byte>>4);value=nibble*2-15;
      unsigned volume=registers[9];if(volume&0x8000)value=value*3/4;else{unsigned shift=(volume>>13)&3;value=shift?value/(1<<(shift-1)):0;}}
    else value=(c.phase&1)?-int(c.volume):int(c.volume);
    sum+=value;
  }
  sum*=int(((routing>>(left?4:0))&7)+1);
  return sum/(1<<(2-ratio));
}
unsigned HashiGbaPsg::active_mask()const{unsigned result=0;for(unsigned i=0;i<4;i++)if(channel[i].active)result|=1u<<i;return result;}
bool HashiGbaPsg::valid()const{
  if(sequence>7 || next_sequence<=now || next_sequence-now>32768)return false;
  for(unsigned i=0;i<4;i++){const auto& c=channel[i];if(c.frequency>2047 || c.length>(i==2?256u:64u) || c.active>1 || c.dac>1 || c.length_on>1 || c.volume>15 || c.envelope_period>7 || c.envelope_clock>8 || c.envelope_up>1 || c.duty>3 || c.sweep_shadow>2047 || c.sweep_period>7 || c.sweep_clock>8 || c.sweep_shift>7 || c.sweep_down>1 || c.sweep_enabled>1 || c.sweep_used>1 || c.noise_width>1 || c.noise_period>(448u<<15))return false;
    if(c.phase>(i==3?0x7fffu:i==2?63u:7u) || (c.active && c.next<=now))return false;}
  return true;
}
