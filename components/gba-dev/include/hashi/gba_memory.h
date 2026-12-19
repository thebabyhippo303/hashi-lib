// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Owned shared-host address space. No game-specific addresses or emulator types.
// ROM and device callbacks are external resources, never raw-serialized as state.
typedef struct HashiGbaMemory HashiGbaMemory;
typedef struct HashiGbaGraphicsVersions {uint64_t vram[24],palette,oam;} HashiGbaGraphicsVersions;
// Renderer-only write epochs scoped to this memory instance, not global hashes
// and not game state. CPU/device writers publish changes before scene capture.
const HashiGbaGraphicsVersions* hashi_gba_memory_graphics_versions(const HashiGbaMemory*);
typedef struct HashiGbaMemoryDevices {
  void* user;
  // Return 1 handled, 0 unhandled, -1 fault. Access widths are 1/2/4.
  int (*read)(void*, uint32_t address, unsigned width, uint32_t* value);
  int (*write)(void*, uint32_t address, unsigned width, uint32_t value);
} HashiGbaMemoryDevices;
HashiGbaMemory* hashi_gba_memory_create(const void* rom, size_t bytes, HashiGbaMemoryDevices devices);
void hashi_gba_memory_destroy(HashiGbaMemory*);
// CPU handles unaligned-load rotation; this bus sees aligned physical transfers.
int hashi_gba_memory_read(HashiGbaMemory*, uint32_t address, unsigned width, uint32_t* value);
int hashi_gba_memory_write(HashiGbaMemory*, uint32_t address, unsigned width, uint32_t value);
// RegisterRamReset memory bits0..4; IWRAM top512 bytes (stacks/IRQ data) survive.
void hashi_gba_memory_reset(HashiGbaMemory*, unsigned flags);
void hashi_gba_memory_display_mode(HashiGbaMemory*, unsigned mode);
// Immutable views for the host's graphics snapshot builder. Returned pointer is
// valid until destruction; caller must copy spans before the machine resumes.
const uint8_t* hashi_gba_memory_vram(const HashiGbaMemory*);
const uint8_t* hashi_gba_memory_palette(const HashiGbaMemory*);
const uint8_t* hashi_gba_memory_oam(const HashiGbaMemory*);
// Same contract for the work RAMs (256 KB EWRAM, 32 KB IWRAM): digests, snapshots and diagnostics only.
const uint8_t* hashi_gba_memory_ewram(const HashiGbaMemory*);
// Writes into cartridge ROM space that no device claimed are ignored (mask ROM behaviour) and counted here.
uint64_t hashi_gba_memory_rom_writes_ignored(const HashiGbaMemory*);
// Snapshot of the RAMs and display mode (explicit layout, no ROM/device/epoch state). validate is side-effect free; load
// replaces the RAMs and bumps every graphics epoch so renderer caches refresh.
size_t hashi_gba_memory_snapshot_size(void);
size_t hashi_gba_memory_snapshot_save(const HashiGbaMemory*, uint8_t* out, size_t cap);
int hashi_gba_memory_snapshot_validate(const uint8_t*, size_t);
int hashi_gba_memory_snapshot_load(HashiGbaMemory*, const uint8_t*, size_t);
const uint8_t* hashi_gba_memory_iwram(const HashiGbaMemory*);
#ifdef __cplusplus
}
#endif
