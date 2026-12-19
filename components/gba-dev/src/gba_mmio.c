// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_mmio.h"
#include <string.h>
static void samples(void* user,const int16_t* pcm,size_t frames,unsigned rate){HashiGbaMmio* io=user;if(io->samples)io->samples(io->output_user,pcm,frames,rate);}
static void sound_dma(void* user,unsigned channel,uint64_t cycle){(void)cycle;HashiGbaMmio* io=user;hashi_gba_dma_sound(&io->dma,channel);}
static void timer_overflow(void* user,unsigned timer,uint64_t cycle,int irq){HashiGbaMmio* io=user;if(irq)hashi_gba_irq_request(&io->irq,(uint16_t)(1u<<(3+timer)));if(timer<2)hashi_gba_audio_timer(io->audio,cycle,timer);}
static void lcd_edge(void* user,uint64_t cycle,unsigned line,int hblank,int vblank){
  (void)cycle;HashiGbaMmio* io=user;
  hashi_gba_mmio_video_edge(io,line,hblank,vblank);
  if(hblank && line<160)hashi_gba_dma_trigger(&io->dma,2);
  if(!hblank && line==160)hashi_gba_dma_trigger(&io->dma,1);
}
int hashi_gba_mmio_init(HashiGbaMmio* io,const hashi_gba_audio_config* output){
  if(!io)return 0;
  memset(io,0,sizeof *io);io->keys=0x3ff;io->post=1;
  if(output){io->output_user=output->user;io->samples=output->samples;}
  const hashi_gba_audio_config audio={io,samples,sound_dma};io->audio=hashi_gba_audio_create(&audio);if(!io->audio)return 0;
  hashi_gba_video_init(&io->video);hashi_gba_lcd_init(&io->lcd,lcd_edge,io);hashi_gba_dma_init(&io->dma);hashi_gba_irq_reset(&io->irq);hashi_gba_bus_init(&io->bus);
  hashi_gba_timers_init(&io->timers,timer_overflow,io);return 1;
}
uint64_t hashi_gba_mmio_next(const HashiGbaMmio* io){
  if(!io)return UINT64_MAX;
  if(hashi_gba_dma_busy(&io->dma))return io->now;
  uint64_t next=hashi_gba_timers_next(&io->timers);return next<io->lcd.next?next:io->lcd.next;
}
int hashi_gba_mmio_attach_eeprom(HashiGbaMmio* io,HashiGbaEeprom* e,size_t rom_bytes){
  if(!io || !e || !rom_bytes || rom_bytes>0x2000000)return 0;
  io->eeprom=e;io->rom_bytes=rom_bytes;return 1;
}
int hashi_gba_mmio_dma_unit(HashiGbaMmio* io,unsigned channel){
  if(!io || channel>=4)return 0;
  if(!io->eeprom)return 1;
  HashiGbaEepromTransfer tr;if(!hashi_gba_eeprom_transfer_info(io->eeprom,&tr))return 0;
  const HashiGbaDmaChannel* c=io->dma.channel+channel;
  if(channel!=3 && tr.state==1){if(!hashi_gba_eeprom_transfer_end(io->eeprom,3,HASHI_GBA_EEPROM_END_SUSPENDED))return 0;}
  int src=hashi_gba_eeprom_selects(io->rom_bytes,c->current_source),dst=hashi_gba_eeprom_selects(io->rom_bytes,c->current_destination);
  if(!src && !dst)return 1;
  unsigned width=c->sound || (c->control&0x400)?4:2;
  if(channel!=3 || src==dst || width!=2 || !c->active)return 0;
  HashiGbaEepromDir dir=src?HASHI_GBA_EEPROM_FROM_CHIP:HASHI_GBA_EEPROM_TO_CHIP;
  if(!tr.state)return !c->sequential && hashi_gba_eeprom_transfer_begin(io->eeprom,3,dir,width,c->remaining);
  if(tr.state==2)return hashi_gba_eeprom_transfer_resume(io->eeprom,3,dir,width,c->remaining);
  return tr.channel==3 && tr.direction==(unsigned)dir && tr.width==width && tr.units_left==c->remaining;
}
int hashi_gba_mmio_dma_complete(HashiGbaMmio* io,unsigned channel,int irq){
  if(!io || channel>=4)return 0;
  if(channel==3 && io->eeprom){HashiGbaEepromTransfer tr;hashi_gba_eeprom_transfer_info(io->eeprom,&tr);
    if(tr.state && !hashi_gba_eeprom_transfer_end(io->eeprom,3,HASHI_GBA_EEPROM_END_COMPLETE))return 0;}
  if(irq)hashi_gba_irq_request(&io->irq,(uint16_t)(1u<<(8+channel)));
  return 1;
}
void hashi_gba_mmio_destroy(HashiGbaMmio* io){if(io){hashi_gba_audio_destroy(io->audio);io->audio=0;}}
int hashi_gba_mmio_advance(HashiGbaMmio* io,uint64_t until){
  if(!io || !io->audio || until<io->now || until>UINT64_MAX-1232)return 0;
  while(io->now<until){
    uint64_t next=until;
    if(io->lcd.next<next)next=io->lcd.next;
    uint64_t timer=hashi_gba_timers_next(&io->timers);if(timer<next)next=timer;
    io->now=next;
    if(!hashi_gba_timers_advance(&io->timers,next) || !hashi_gba_lcd_advance(&io->lcd,next) || hashi_gba_audio_advance(io->audio,next)!=HASHI_GBA_AUDIO_OK)return 0;
  }
  return 1;
}
static int read16(HashiGbaMmio* io,unsigned at,uint16_t* out){
  if(at<0x60)return hashi_gba_video_read(&io->video,at,out);
  if(at==0x86 || at==0x8a){*out=0;return 1;}
  if((at>=0x60 && at<=0x84) || at==0x88 || (at>=0x90 && at<=0x9e))return hashi_gba_audio_read16(io->audio,io->now,at,out)==HASHI_GBA_AUDIO_OK;
  if(at>=0xb0 && at<0xe0){uint32_t value;if(!hashi_gba_dma_read(&io->dma,at,2,&value))return 0;*out=(uint16_t)value;return 1;}
  if(at>=0x100 && at<0x110){const HashiGbaTimer* t=io->timers.timer+(at-0x100)/4;*out=(at&2)?t->control:t->counter;return 1;}
  if((at>=0x120 && at<=0x12a) || at==0x134){*out=0;return 1;} // serial port registers are not implemented: read zero
  if(at==0x130){*out=io->keys;return 1;}if(at==0x132){*out=io->key_control;return 1;}
  if(at==0x204){*out=io->bus.waitcnt;return 1;}
  if(at==0x300){*out=io->post;return 1;}
  return hashi_gba_irq_read(&io->irq,at,out);
}
static int absent_sram(const HashiGbaMmio* io,uint32_t address,unsigned width){
  return io && io->eeprom && width==1 && (address&0xfe000000u)==0x0e000000u;
}
int hashi_gba_mmio_read(void* user,uint32_t address,unsigned width,uint32_t* value){
  HashiGbaMmio* io=user;
  if(io && io->eeprom && hashi_gba_eeprom_selects(io->rom_bytes,address))return hashi_gba_eeprom_read(io->eeprom,io->now,address,width,value);
  if(value && absent_sram(io,address,width)){*value=0;return 1;} // an EEPROM cartridge has no SRAM/flash in this window
  if(!io || !value || address<0x04000000 || address>=0x04000400 || (width!=1 && width!=2 && width!=4) || (address&(width-1)))return 0;
  unsigned at=address-0x04000000;uint16_t low,high;
  if(!read16(io,at&~1u,&low))return 0;
  if(width==1){*value=(low>>((at&1)*8))&255;return 1;}
  *value=low;if(width==4){if(!read16(io,at+2,&high))return 0;*value|=(uint32_t)high<<16;}return 1;
}
static int write16(HashiGbaMmio* io,unsigned at,uint16_t value,uint16_t mask){
  if(at<0x60){uint16_t irq;int ok=hashi_gba_video_write(&io->video,at,value,mask,&irq);if(ok)hashi_gba_irq_request(&io->irq,irq);return ok;}
  if(at>=0x60 && at<=0x9e){
    if(at==0x86 || at==0x8a || at==0x8c || at==0x8e)return 1;
    return hashi_gba_audio_write_masked(io->audio,io->now,at,value,mask)==HASHI_GBA_AUDIO_OK;
  }
  if(at>=0x100 && at<0x110){unsigned i=(at-0x100)/4;HashiGbaTimer* t=io->timers.timer+i;uint16_t old=(at&2)?t->control:t->reload;value=(old&~mask)|(value&mask);return (at&2)?hashi_gba_timer_control(&io->timers,io->now,i,value):hashi_gba_timer_reload(&io->timers,io->now,i,value);}
  if((at>=0x120 && at<=0x12a) || at==0x134){(void)value;(void)mask;return 1;} // serial port registers are not implemented: writes ignored
  if(at==0x130)return 1;
  if(at==0x132){io->key_control=((io->key_control&~mask)|(value&mask))&0xc3ff;return 1;}
  if(at==0x204){hashi_gba_bus_waitcnt(&io->bus,value,mask);return 1;}
  if(at==0x300){if(mask&255)io->post|=value&1;if(mask&0xff00){if(value&0x8000)return 0;io->halt=1;}return 1;}
  return hashi_gba_irq_write(&io->irq,at,value,mask);
}
int hashi_gba_mmio_write(void* user,uint32_t address,unsigned width,uint32_t value){
  HashiGbaMmio* io=user;
  if(io && io->eeprom && hashi_gba_eeprom_selects(io->rom_bytes,address))return hashi_gba_eeprom_write(io->eeprom,io->now,address,width,value);
  if(absent_sram(io,address,width))return 1; // writes retain nothing without SRAM/flash
  if(!io || address<0x04000000 || address>=0x04000400 || (width!=1 && width!=2 && width!=4) || (address&(width-1)))return 0;
  unsigned at=address-0x04000000;
  if(at>=0xb0 && at<0xe0){
    uint16_t before=io->dma.channel[3].control;
    int ok=hashi_gba_dma_write(&io->dma,at,width,value);
    if(ok && io->eeprom && (before&0x8000) && !(io->dma.channel[3].control&0x8000)){
      HashiGbaEepromTransfer tr;hashi_gba_eeprom_transfer_info(io->eeprom,&tr);
      if(tr.state && !hashi_gba_eeprom_transfer_end(io->eeprom,3,HASHI_GBA_EEPROM_END_CANCELLED))return 0;
    }
    return ok;
  }
  if(at>=0xa0 && at+width<=0xa8)return hashi_gba_audio_push(io->audio,io->now,(at-0xa0)/4,value,width)==HASHI_GBA_AUDIO_OK;
  if(width==1)return write16(io,at&~1u,(uint16_t)(value<<((at&1)*8)),(uint16_t)(255u<<((at&1)*8)));
  if(!write16(io,at,(uint16_t)value,0xffff))return 0;
  return width==2 || write16(io,at+2,(uint16_t)(value>>16),0xffff);
}
void hashi_gba_mmio_keys(HashiGbaMmio* io,uint16_t pressed){if(io)io->keys=(uint16_t)(~pressed)&0x3ff;}
uint16_t hashi_gba_mmio_video_edge(HashiGbaMmio* io,unsigned line,int hblank,int vblank){
  if(!io)return 0;
  uint16_t irq=hashi_gba_video_position(&io->video,line,hblank,vblank);hashi_gba_irq_request(&io->irq,irq);return irq;
}
int hashi_gba_mmio_apply_handover(HashiGbaMmio* io){
  if(!io || io->now)return 0; // only on a fresh machine
  if(!hashi_gba_mmio_write(io,0x04000000,2,0x0080) || !hashi_gba_mmio_write(io,0x04000004,2,0x0000) || !hashi_gba_mmio_write(io,0x04000082,2,0x880e) ||
     !hashi_gba_mmio_write(io,0x040000de,2,0x0000) || !hashi_gba_mmio_write(io,0x04000200,2,0x0000))return 0;
  io->timers.timer[0].counter=0xfe94;io->post=1;
  return hashi_gba_lcd_seek(&io->lcd,HASHI_GBA_HANDOVER_SCAN_CLOCK);
}
int hashi_gba_mmio_reset_devices(HashiGbaMmio* io,unsigned flags){
  if(!io)return 0;
  // Only the documented forced-blank effect is qualified so far. The memory
  // half is handled by shared host. Explicitly reject pending serial/sound/IO reset.
  if(flags&0xe0)return 0;
  hashi_gba_video_force_blank(&io->video);return 1;
}

// ---- snapshot (explicit little-endian fields)
typedef struct Cur {uint8_t* p;const uint8_t* r;} Cur;
static void w8(Cur* c,uint8_t v){*c->p++=v;} static void w16(Cur* c,uint16_t v){w8(c,(uint8_t)v);w8(c,(uint8_t)(v>>8));}
static void w32(Cur* c,uint32_t v){w16(c,(uint16_t)v);w16(c,(uint16_t)(v>>16));} static void w64(Cur* c,uint64_t v){w32(c,(uint32_t)v);w32(c,(uint32_t)(v>>32));}
static uint8_t r8(Cur* c){return *c->r++;} static uint16_t r16(Cur* c){uint16_t v=r8(c);return (uint16_t)(v|(uint16_t)r8(c)<<8);}
static uint32_t r32(Cur* c){uint32_t v=r16(c);return v|(uint32_t)r16(c)<<16;} static uint64_t r64(Cur* c){uint64_t v=r32(c);return v|(uint64_t)r32(c)<<32;}
enum { MMIO_SNAP_MAGIC=0x314f494du, MMIO_FIXED=4+4+0x60+(8+8+8+2+1+1)+4*(4*4+4+2+2+1+1+1)+1+(8+4*8)+(2+2+2)+(2+4*3+4)+(2+2+1+1)+8 };
size_t hashi_gba_mmio_snapshot_size(const HashiGbaMmio* io){(void)io;return MMIO_FIXED+hashi_gba_audio_state_size();}
size_t hashi_gba_mmio_snapshot_save(const HashiGbaMmio* io,uint8_t* out,size_t cap){
  if(!io || !out || cap<hashi_gba_mmio_snapshot_size(io))return 0;
  Cur c={out,0};w32(&c,MMIO_SNAP_MAGIC);w32(&c,(uint32_t)hashi_gba_audio_state_size());
  for(unsigned i=0;i<0x60;i++)w8(&c,io->video.io[i]);
  w64(&c,io->lcd.now);w64(&c,io->lcd.next);w64(&c,io->lcd.frames);w16(&c,io->lcd.line);w8(&c,io->lcd.hblank);w8(&c,0);
  for(unsigned i=0;i<4;i++){const HashiGbaDmaChannel* d=io->dma.channel+i;w32(&c,d->source);w32(&c,d->destination);w32(&c,d->current_source);w32(&c,d->current_destination);w32(&c,d->remaining);w16(&c,d->count);w16(&c,d->control);w8(&c,d->active);w8(&c,d->sound);w8(&c,d->sequential);}
  w8(&c,io->dma.pending);
  w64(&c,io->timers.now);for(unsigned i=0;i<4;i++){w16(&c,io->timers.timer[i].reload);w16(&c,io->timers.timer[i].counter);w16(&c,io->timers.timer[i].control);w16(&c,io->timers.timer[i].phase);}
  w16(&c,io->irq.enabled);w16(&c,io->irq.requested);w16(&c,io->irq.master);
  w16(&c,io->bus.waitcnt);w32(&c,io->bus.prefetch_head);w32(&c,io->bus.prefetch_tail);w32(&c,io->bus.prefetch_remaining);w8(&c,io->bus.prefetch_count);w8(&c,io->bus.prefetch_active);w8(&c,io->bus.prefetch_blocked);w8(&c,io->bus.disabled_i_nonseq);
  w16(&c,io->keys);w16(&c,io->key_control);w8(&c,io->post);w8(&c,io->halt);
  w64(&c,io->now);
  const size_t a=hashi_gba_audio_save(io->audio,c.p,hashi_gba_audio_state_size());if(a!=hashi_gba_audio_state_size())return 0;
  return MMIO_FIXED+a;
}
int hashi_gba_mmio_snapshot_validate(const HashiGbaMmio* io,const uint8_t* in,size_t n){
  if(!io || !in || n!=hashi_gba_mmio_snapshot_size(io))return 0;
  Cur c={0,in};if(r32(&c)!=MMIO_SNAP_MAGIC || r32(&c)!=hashi_gba_audio_state_size())return 0;
  c.r+=0x60;const uint64_t lnow=r64(&c),lnext=r64(&c);r64(&c);const uint16_t line=r16(&c);const uint8_t hb=r8(&c);if(r8(&c))return 0;
  if(lnext<lnow || line>=228 || hb>1)return 0;
  for(unsigned i=0;i<4;i++){c.r+=4*5+2*2;const uint8_t act=r8(&c),snd=r8(&c),seq=r8(&c);if(act>1||snd>1||seq>1)return 0;}
  if(r8(&c)>15)return 0;
  const uint64_t tnow=r64(&c);for(unsigned i=0;i<4;i++){c.r+=6;const uint16_t ph=r16(&c);if(ph>=1024)return 0;}
  c.r+=6;c.r+=2+12;c.r+=4;c.r+=2;c.r+=2;const uint8_t post=r8(&c),halt=r8(&c);if(post>1||halt>1)return 0;
  const uint64_t now=r64(&c);if(tnow>now || lnow>now)return 0;
  hashi_gba_audio_context* probe=hashi_gba_audio_create(&(hashi_gba_audio_config){0,0,0});if(!probe)return 0;const int ok=hashi_gba_audio_load(probe,c.r,hashi_gba_audio_state_size());hashi_gba_audio_destroy(probe);
  return ok;
}
int hashi_gba_mmio_snapshot_load(HashiGbaMmio* io,const uint8_t* in,size_t n){
  if(!hashi_gba_mmio_snapshot_validate(io,in,n))return 0;
  Cur c={0,in};r32(&c);r32(&c);
  for(unsigned i=0;i<0x60;i++)io->video.io[i]=r8(&c);
  io->lcd.now=r64(&c);io->lcd.next=r64(&c);io->lcd.frames=r64(&c);io->lcd.line=r16(&c);io->lcd.hblank=r8(&c);r8(&c);
  for(unsigned i=0;i<4;i++){HashiGbaDmaChannel* d=io->dma.channel+i;d->source=r32(&c);d->destination=r32(&c);d->current_source=r32(&c);d->current_destination=r32(&c);d->remaining=r32(&c);d->count=r16(&c);d->control=r16(&c);d->active=r8(&c);d->sound=r8(&c);d->sequential=r8(&c);}
  io->dma.pending=r8(&c);
  io->timers.now=r64(&c);for(unsigned i=0;i<4;i++){io->timers.timer[i].reload=r16(&c);io->timers.timer[i].counter=r16(&c);io->timers.timer[i].control=r16(&c);io->timers.timer[i].phase=r16(&c);}
  io->irq.enabled=r16(&c);io->irq.requested=r16(&c);io->irq.master=r16(&c);
  io->bus.waitcnt=r16(&c);io->bus.prefetch_head=r32(&c);io->bus.prefetch_tail=r32(&c);io->bus.prefetch_remaining=r32(&c);io->bus.prefetch_count=r8(&c);io->bus.prefetch_active=r8(&c);io->bus.prefetch_blocked=r8(&c);io->bus.disabled_i_nonseq=r8(&c);
  io->keys=r16(&c);io->key_control=r16(&c);io->post=r8(&c);io->halt=r8(&c);
  io->now=r64(&c);
  return hashi_gba_audio_load(io->audio,c.r,hashi_gba_audio_state_size());
}
