// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_irq.h"
void hashi_gba_irq_reset(HashiGbaIrq* irq){if(irq)*irq=(HashiGbaIrq){0,0,0};}
void hashi_gba_irq_request(HashiGbaIrq* irq,uint16_t sources){if(irq)irq->requested|=sources&0x3fff;}
int hashi_gba_irq_read(const HashiGbaIrq* irq,unsigned offset,uint16_t* value){
  if(!irq || !value)return 0;
  switch(offset){case 0x200:*value=irq->enabled;return 1;case 0x202:*value=irq->requested;return 1;case 0x208:*value=irq->master;return 1;default:return 0;}
}
int hashi_gba_irq_write(HashiGbaIrq* irq,unsigned offset,uint16_t value,uint16_t mask){
  if(!irq)return 0;
  switch(offset){
    case 0x200:irq->enabled=((irq->enabled&~mask)|(value&mask))&0x3fff;return 1;
    case 0x202:irq->requested&=~(value&mask&0x3fff);return 1;
    case 0x208:irq->master=((irq->master&~mask)|(value&mask))&1;return 1;
    default:return 0;
  }
}
int hashi_gba_irq_asserted(const HashiGbaIrq* irq){return irq && irq->master && (irq->enabled&irq->requested);}
int hashi_gba_irq_wakes_halt(const HashiGbaIrq* irq){return irq && (irq->enabled&irq->requested);}
