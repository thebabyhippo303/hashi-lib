// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_dma.h"
#include <string.h>
void hashi_gba_dma_init(HashiGbaDma* d){if(d)memset(d,0,sizeof *d);}
int hashi_gba_dma_control(HashiGbaDma* d,unsigned i,uint16_t control){
  if(!d || i>=4)return 0;
  if((control&0x8000) && (((control>>7)&3)==3 || (control&0x800)))return 0; // prohibited source mode / unimplemented cartridge DRQ
  HashiGbaDmaChannel* c=d->channel+i;
  const int start=(control&0x8000) && !(c->control&0x8000);
  c->control=control;
  if(!(control&0x8000)){c->active=0;c->remaining=0;d->pending&=~(1u<<i);return 1;}
  if(start){
    const unsigned width=control&0x400?4:2;
    c->current_source=c->source&(i?0x0fffffffu:0x07ffffffu)&~(width-1);
    c->current_destination=c->destination&(i==3?0x0fffffffu:0x07ffffffu)&~(width-1);
    c->active=0;c->sound=0;c->sequential=0;
    if(!((control>>12)&3))d->pending|=1u<<i;
  }
  return 1;
}
void hashi_gba_dma_trigger(HashiGbaDma* d,unsigned timing){
  if(!d || timing<1 || timing>2)return;
  for(unsigned i=0;i<4;i++)if((d->channel[i].control&0x8000) && ((d->channel[i].control>>12)&3)==timing)d->pending|=1u<<i;
}
void hashi_gba_dma_sound(HashiGbaDma* d,unsigned sound){
  if(!d || sound>1)return;
  for(unsigned i=1;i<=2;i++){
    HashiGbaDmaChannel* c=d->channel+i;
    if((c->control&0xb000)==0xb000 && (c->current_destination&~3u)==0x040000a0+sound*4){c->sound=1;d->pending|=1u<<i;}
  }
}
int hashi_gba_dma_busy(const HashiGbaDma* d){if(!d)return 0;if(d->pending)return 1;for(unsigned i=0;i<4;i++)if(d->channel[i].active)return 1;return 0;}
int hashi_gba_dma_step(HashiGbaDma* d,const HashiGbaDmaBus* bus){
  if(!d || !bus || !bus->read || !bus->write)return -1;
  unsigned i=0;while(i<4 && !d->channel[i].active && !(d->pending&(1u<<i)))++i;
  if(i==4)return 0;
  HashiGbaDmaChannel* c=d->channel+i;
  if(!c->active){
    d->pending&=~(1u<<i);
    if(!(c->control&0x8000))return -1;
    c->active=1;c->sequential=0;
    const uint32_t mask=i==3?0xffff:0x3fff;
    c->remaining=c->sound?4:(c->count&mask)?c->count&mask:mask+1;
    if(c->sound){c->current_source&=~3u;c->current_destination&=~3u;}
  }
  const unsigned width=c->sound || (c->control&0x400)?4:2;
  const unsigned source_mode=(c->control>>7)&3,dest_mode=(c->control>>5)&3;
  uint32_t value;
  if(!bus->read(bus->user,i,c->current_source,width,c->sequential && source_mode==0,&value) ||
     !bus->write(bus->user,i,c->current_destination,width,c->sequential && (dest_mode==0 || dest_mode==3) && !c->sound,value))return -1;
  if(source_mode!=2)c->current_source=(c->current_source+(source_mode==1?0u-width:width))&(i?0x0fffffff:0x07ffffff);
  if(!c->sound && dest_mode!=2)c->current_destination=(c->current_destination+(dest_mode==1?0u-width:width))&(i==3?0x0fffffff:0x07ffffff);
  c->sequential=1;
  if(!--c->remaining){
    c->active=0;
    if((c->control&0x200) && ((c->control>>12)&3)){
      if(dest_mode==3)c->current_destination=c->destination&(i==3?0x0fffffffu:0x07ffffffu)&~(width-1);
    } else {c->control&=~0x8000;d->pending&=~(1u<<i);}
    if(bus->complete)bus->complete(bus->user,i,(c->control&0x4000)!=0);
  }
  return 1;
}

int hashi_gba_dma_write(HashiGbaDma* d,unsigned offset,unsigned width,uint32_t value){
  if(!d || (width!=1 && width!=2 && width!=4) || (offset&(width-1)) || offset<0xb0 || offset+width>0xe0)return 0;
  const unsigned channel=(offset-0xb0)/12,at=(offset-0xb0)%12;
  if(at+width>12)return 0;
  HashiGbaDmaChannel* c=d->channel+channel;uint16_t control=c->control;int control_written=0;
  for(unsigned j=0;j<width;j++){
    const unsigned byte=at+j;const uint32_t v=(value>>(j*8))&255;
    if(byte<4)c->source=(c->source&~(255u<<(byte*8)))|(v<<(byte*8));
    else if(byte<8)c->destination=(c->destination&~(255u<<((byte-4)*8)))|(v<<((byte-4)*8));
    else if(byte<10)c->count=(uint16_t)((c->count&~(255u<<((byte-8)*8)))|(v<<((byte-8)*8)));
    else {control=(uint16_t)((control&~(255u<<((byte-10)*8)))|(v<<((byte-10)*8)));control_written=1;}
  }
  return !control_written || hashi_gba_dma_control(d,channel,control);
}
int hashi_gba_dma_read(const HashiGbaDma* d,unsigned offset,unsigned width,uint32_t* value){
  if(!d || !value || (width!=1 && width!=2 && width!=4) || (offset&(width-1)) || offset<0xb0 || offset+width>0xe0)return 0;
  const unsigned channel=(offset-0xb0)/12,at=(offset-0xb0)%12;
  if(at<8 || at+width>12)return 0;
  const uint32_t control=(uint32_t)(d->channel[channel].control&0xffe0)<<16;
  *value=(control>>((at-8)*8))&(width==4?UINT32_MAX:(1u<<(width*8))-1);return 1;
}
