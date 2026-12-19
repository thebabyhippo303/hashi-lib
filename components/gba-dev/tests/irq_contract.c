// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_irq.h"
#include <assert.h>
#include <stdio.h>
int main(void){
  HashiGbaIrq irq;hashi_gba_irq_reset(&irq);hashi_gba_irq_request(&irq,0xffff);
  assert(irq.requested==0x3fff && !hashi_gba_irq_asserted(&irq));
  assert(hashi_gba_irq_write(&irq,0x200,0xffff,0x00ff));assert(irq.enabled==255);
  assert(!hashi_gba_irq_asserted(&irq) && hashi_gba_irq_wakes_halt(&irq));
  assert(hashi_gba_irq_write(&irq,0x208,1,0xffff));assert(hashi_gba_irq_asserted(&irq));
  assert(hashi_gba_irq_write(&irq,0x202,0x000f,0xffff));assert(irq.requested==0x3ff0);
  assert(hashi_gba_irq_write(&irq,0x202,0x00ff,0xffff));assert(!hashi_gba_irq_asserted(&irq));
  assert(hashi_gba_irq_write(&irq,0x200,0x3f00,0xff00));assert(hashi_gba_irq_asserted(&irq));
  assert(hashi_gba_irq_write(&irq,0x208,0xff00,0xff00));assert(irq.master==1);
  uint16_t value;assert(hashi_gba_irq_read(&irq,0x202,&value) && value==0x3f00);
  assert(!hashi_gba_irq_read(&irq,0x204,&value));
  puts("PASS native IRQ enable/request/master, write-one acknowledgment, byte masks and HALT wake");
}
