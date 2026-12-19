// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Native shared-host IRQ controller. Event producers call request at their
// scheduled assertion time; CPU exception entry happens at an instruction boundary.
typedef struct HashiGbaIrq {uint16_t enabled,requested,master;} HashiGbaIrq;
void hashi_gba_irq_reset(HashiGbaIrq*);
void hashi_gba_irq_request(HashiGbaIrq*,uint16_t sources);
int hashi_gba_irq_read(const HashiGbaIrq*,unsigned io_offset,uint16_t* value);
int hashi_gba_irq_write(HashiGbaIrq*,unsigned io_offset,uint16_t value,uint16_t write_mask);
int hashi_gba_irq_asserted(const HashiGbaIrq*);
int hashi_gba_irq_wakes_halt(const HashiGbaIrq*);
#ifdef __cplusplus
}
#endif
