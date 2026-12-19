// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum HashiGbaBiosResult {
  HASHI_GBA_BIOS_OK, HASHI_GBA_BIOS_UNIMPLEMENTED,
  HASHI_GBA_BIOS_MEMORY_FAULT, HASHI_GBA_BIOS_BAD_ARGUMENT,
  HASHI_GBA_BIOS_DIVIDE_BY_ZERO
} HashiGbaBiosResult;
// Shared-host memory boundary. Width is 1, 2 or 4, values are little-endian.
// Callbacks return 1 on success. They own memory mapping and device side effects.
// The native BIOS service never executes guest instructions or accesses a ROM directly.
typedef struct HashiGbaBiosBus {
  void* user;
  int (*read)(void*, uint32_t address, unsigned width, uint32_t* value);
  int (*write)(void*, uint32_t address, unsigned width, uint32_t value);
} HashiGbaBiosBus;
typedef struct HashiGbaBiosContract {
  uint32_t result_register_mask; /* documented outputs; compare these */
  uint32_t undefined_scratch_mask; /* r0/r1/r3 not documented as outputs */
  uint8_t memory_output, native_implemented;
  uint8_t timing_qualified, undocumented_clobbers_qualified;
} HashiGbaBiosContract;
HashiGbaBiosContract hashi_gba_bios_contract(unsigned service);
// Implements documented result/data semantics. Guest timing and undocumented
// clobbers are not qualified yet: do not wire into a release SWI dispatcher until
// reference comparisons and shared-host scheduling are complete.
HashiGbaBiosResult hashi_gba_bios_call(unsigned service, uint32_t registers[16],
                                      const HashiGbaBiosBus* bus);
#ifdef __cplusplus
}
#endif
