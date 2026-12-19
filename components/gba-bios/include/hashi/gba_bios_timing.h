// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Guest-cycle costs of BIOS services executed natively.
 *
 * The BIOS services in gba_bios.c run in zero guest time; the real BIOS routines take
 * hundreds to hundreds of thousands of cycles, which changes in which frame loads finish and therefore
 * the game's animation/music phase. This module charges a modelled duration per call.
 *
 * PROVISIONAL cycle-cost model (approximate bus-class cycle counts; not hardware-measured silicon timing). CpuSet/CpuFastSet fit as base + n*k per
 * bus class within 10 cycles; LZ77 as a function of the stream's literal/match structure within 265 cycles.
 * Unmeasured classes and services use a bus-cost formula or rough constants, marked below.
 * None of this is qualified against Nintendo's BIOS on hardware; replace the table when measured. */

enum { HASHI_GBA_BIOS_TIMING_NONE=0, HASHI_GBA_BIOS_TIMING_MEASURED_V1=1 };

typedef enum HashiGbaBiosRegion { HASHI_GBA_REGION_IWRAM, HASHI_GBA_REGION_EWRAM, HASHI_GBA_REGION_VIDEO, HASHI_GBA_REGION_ROM, HASHI_GBA_REGION_OTHER } HashiGbaBiosRegion;
HashiGbaBiosRegion hashi_gba_bios_region(uint32_t address);

/* CpuSet (0x0b) / CpuFastSet (0x0c): r0 source, r1 destination, r2 control (count | fill<<24 | word<<26). */
uint32_t hashi_gba_bios_timing_copy(unsigned service, uint32_t source, uint32_t destination, uint32_t control);
/* LZ77 (0x11 WRAM, 0x12 VRAM): counts of the compressed stream the service consumed. */
uint32_t hashi_gba_bios_timing_lz77(unsigned service, uint32_t literals, uint32_t matches, uint32_t match_bytes);
/* Div (0x06, 0x07 with the same cost): numerator r0, denominator r1. ArcTan2 (0x0a): x r0, y r1 (signed 16-bit). */
uint32_t hashi_gba_bios_timing_div(uint32_t numerator, uint32_t denominator);
uint32_t hashi_gba_bios_timing_arctan2(uint32_t x, uint32_t y);
/* RegisterRamReset (0x01): flag bits as the service receives them. */
uint32_t hashi_gba_bios_timing_ram_reset(unsigned flags);
/* Services with no measurement (arithmetic, affine, other decoders): rough constants; out_bytes for decoders. */
uint32_t hashi_gba_bios_timing_other(unsigned service, uint32_t out_bytes);
/* 1 when the service's model comes from measurements, 0 when it is a placeholder constant. */
int hashi_gba_bios_timing_measured(unsigned service);
#ifdef __cplusplus
}
#endif
