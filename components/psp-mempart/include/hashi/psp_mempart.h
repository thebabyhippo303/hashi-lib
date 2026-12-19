// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
/*
 * hashi/psp_mempart.h - clean-room deterministic PSP partition memory allocator.
 *
 * Models PSP SysMem partition allocation semantics over an arbitrary virtual
 * address range [base, end) with configurable granule alignment (e.g. 256 bytes
 * for user memory partitions or 8 bytes for VPL sub-partitions):
 *   - LOW          (0): lowest fitting gap, granule-aligned
 *   - HIGH         (1): highest fitting gap, granule-aligned
 *   - ADDR         (2): exact address (rounded down to granule)
 *   - LOW_ALIGNED  (3): lowest fitting gap aligned to a power-of-two boundary
 *   - HIGH_ALIGNED (4): highest fitting gap aligned to a power-of-two boundary
 *
 * Pure deterministic C11 with zero external dependencies and no dynamic allocation.
 */
#ifndef HASHI_PSP_MEMPART_H
#define HASHI_PSP_MEMPART_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HASHI_PSP_MEMPART_MAX_BLOCKS 512

enum {
  HASHI_PSP_MEM_LOW = 0,
  HASHI_PSP_MEM_HIGH = 1,
  HASHI_PSP_MEM_ADDR = 2,
  HASHI_PSP_MEM_LOW_ALIGNED = 3,
  HASHI_PSP_MEM_HIGH_ALIGNED = 4
};

enum {
  HASHI_PSP_MEM_OK = 0,
  HASHI_PSP_MEM_ERR_ARG = -1,
  HASHI_PSP_MEM_ERR_TYPE = -2,
  HASHI_PSP_MEM_ERR_ALIGN = -3,
  HASHI_PSP_MEM_ERR_NOMEM = -4,
  HASHI_PSP_MEM_ERR_NOTFOUND = -5
};

typedef struct HashiPspMemBlock {
  uint32_t uid;
  uint32_t addr;
  uint32_t size;
  uint32_t alloc_type;
  char name[32];
  uint8_t used;
} HashiPspMemBlock;

typedef struct HashiPspMemPart {
  uint32_t base;
  uint32_t end;
  uint32_t granule;
  uint32_t next_gen;
  uint32_t active_count;
  HashiPspMemBlock blocks[HASHI_PSP_MEMPART_MAX_BLOCKS];
} HashiPspMemPart;

/* Initialize a partition covering [base, end). `granule` must be a power of two >= 1
 * (0 defaults to 256 bytes). Returns HASHI_PSP_MEM_OK or HASHI_PSP_MEM_ERR_ARG. */
int hashi_psp_mempart_init(HashiPspMemPart* p, uint32_t base, uint32_t end, uint32_t granule);

/* Allocate a block; returns positive UID (> 0) on success, or negative HASHI_PSP_MEM_ERR_*.
 * For HASHI_PSP_MEM_ADDR, `addr_or_align` is the requested guest address.
 * For HASHI_PSP_MEM_LOW_ALIGNED / HIGH_ALIGNED, `addr_or_align` is the power-of-two alignment. */
int32_t hashi_psp_mempart_alloc(HashiPspMemPart* p, const char* name, uint32_t alloc_type,
                                uint32_t size, uint32_t addr_or_align);

/* Free a previously allocated block by UID. */
int hashi_psp_mempart_free(HashiPspMemPart* p, uint32_t uid);

/* Query block address / size by UID (returns 0 if unknown). */
uint32_t hashi_psp_mempart_addr(const HashiPspMemPart* p, uint32_t uid);
uint32_t hashi_psp_mempart_size(const HashiPspMemPart* p, uint32_t uid);
const HashiPspMemBlock* hashi_psp_mempart_find(const HashiPspMemPart* p, uint32_t uid);

/* Partition free-space queries. */
uint32_t hashi_psp_mempart_total_free(const HashiPspMemPart* p);
uint32_t hashi_psp_mempart_max_free(const HashiPspMemPart* p);

#ifdef __cplusplus
}
#endif

#endif
