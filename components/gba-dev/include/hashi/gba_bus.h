// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Pointer-free timing state; serialize fields explicitly, not struct bytes.
 * The queue stores addresses/timing only: immutable ROM values remain owned by
 * the memory/cart module. Partial transfers consume clocks before becoming one
 * of eight completed 16-bit queue entries. */
typedef struct HashiGbaBusControl {
 uint16_t waitcnt;
 uint32_t prefetch_head,prefetch_tail,prefetch_remaining;
 uint8_t prefetch_count,prefetch_active,prefetch_blocked,disabled_i_nonseq;
} HashiGbaBusControl;
typedef enum HashiGbaBusCostResult {HASHI_GBA_BUS_OK,HASHI_GBA_BUS_INVALID,HASHI_GBA_BUS_PREFETCH_REQUIRED} HashiGbaBusCostResult;
typedef enum HashiGbaBusMaster {HASHI_GBA_BUS_CPU,HASHI_GBA_BUS_DMA} HashiGbaBusMaster;
void hashi_gba_bus_init(HashiGbaBusControl*);
void hashi_gba_bus_waitcnt(HashiGbaBusControl*,uint16_t value,uint16_t write_mask);
/* Pure physical unprefetched access costs. Enabled ROM instruction prefetch
 * explicitly requires the stateful controller; never silently use this fallback. */
HashiGbaBusCostResult hashi_gba_bus_cost(const HashiGbaBusControl*,uint32_t address,unsigned width,int sequential,int instruction_fetch,uint32_t* clocks);
/* DEVELOPMENT phase model. Host supplies actual ordered CPU bus phases; this
 * accounts their costs and advances timing state, not global device time.
 * Non-ROM data accesses credit cartridge-idle time automatically. DMA/ROM-data
 * flush the instruction stream. Code from RAM/BIOS stops ROM prefetch entirely.
 * The host must explicitly opt into an unqualified phase policy for this API. */
HashiGbaBusCostResult hashi_gba_bus_access(HashiGbaBusControl*,uint32_t address,unsigned width,int sequential,int instruction_fetch,HashiGbaBusMaster,uint32_t* clocks);
/* Internal clocks only. code_continues is false on PC-writing instructions;
 * disabled-prefetch I-cycle bug applies to the next code bus phase otherwise. */
void hashi_gba_bus_internal(HashiGbaBusControl*,uint32_t clocks,int code_continues);
/* Native firmware entry, bus owner changes and external discontinuities.
 * Also call before the first (!SEQUENTIAL) CPU ACCESS_REFILL code beat.
 * Ordinary next-code N phases after RAM data are not stream breaks. */
void hashi_gba_bus_break(HashiGbaBusControl*);
/* Remains zero until external hardware phase qualification is complete. */
int hashi_gba_bus_phase_qualified(void);
#ifdef __cplusplus
}
#endif
