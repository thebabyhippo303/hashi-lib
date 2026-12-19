// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Deterministic PSP partition memory allocator.
#include <hashi/psp_mempart.h>
#include <string.h>

static int is_pow2(uint32_t v) {
  return v != 0 && (v & (v - 1u)) == 0;
}

int hashi_psp_mempart_init(HashiPspMemPart* p, uint32_t base, uint32_t end, uint32_t granule) {
  if (!p || base >= end) return HASHI_PSP_MEM_ERR_ARG;
  if (granule == 0) granule = 0x100u;
  if (!is_pow2(granule)) return HASHI_PSP_MEM_ERR_ARG;
  memset(p, 0, sizeof *p);
  p->base = (base + granule - 1u) & ~(granule - 1u);
  p->end = end & ~(granule - 1u);
  if (p->base >= p->end) return HASHI_PSP_MEM_ERR_ARG;
  p->granule = granule;
  p->next_gen = 1;
  return HASHI_PSP_MEM_OK;
}

static int overlaps(const HashiPspMemPart* p, uint32_t a, uint32_t size) {
  uint64_t a_end = (uint64_t)a + size;
  for (uint32_t i = 0; i < HASHI_PSP_MEMPART_MAX_BLOCKS; i++) {
    const HashiPspMemBlock* b = &p->blocks[i];
    if (!b->used) continue;
    uint64_t b_end = (uint64_t)b->addr + b->size;
    if ((uint64_t)a < b_end && (uint64_t)b->addr < a_end) return 1;
  }
  return 0;
}

int32_t hashi_psp_mempart_alloc(HashiPspMemPart* p, const char* name, uint32_t alloc_type,
                                uint32_t size, uint32_t addr_or_align) {
  if (!p || !is_pow2(p->granule) || p->base >= p->end) return HASHI_PSP_MEM_ERR_ARG;
  if (alloc_type > HASHI_PSP_MEM_HIGH_ALIGNED) return HASHI_PSP_MEM_ERR_TYPE;
  if ((alloc_type == HASHI_PSP_MEM_LOW_ALIGNED || alloc_type == HASHI_PSP_MEM_HIGH_ALIGNED) &&
      !is_pow2(addr_or_align)) {
    return HASHI_PSP_MEM_ERR_ALIGN;
  }
  uint32_t lo = p->base;
  uint32_t hi = p->end;
  if (size == 0 || size > hi - lo) return HASHI_PSP_MEM_ERR_NOMEM;

  uint32_t gran = p->granule;
  uint32_t align = (alloc_type == HASHI_PSP_MEM_LOW_ALIGNED || alloc_type == HASHI_PSP_MEM_HIGH_ALIGNED)
                       ? (addr_or_align < gran ? gran : addr_or_align)
                       : gran;
  uint32_t sz = 0;
  uint32_t at = 0;
  int found = 0;

  if (alloc_type == HASHI_PSP_MEM_ADDR) {
    uint32_t a = addr_or_align & ~(gran - 1u);
    uint64_t end_req = ((uint64_t)addr_or_align + size + gran - 1u) & ~(uint64_t)(gran - 1u);
    if (a >= lo && end_req <= hi && end_req > a) {
      sz = (uint32_t)(end_req - a);
      if (!overlaps(p, a, sz)) {
        at = a;
        found = 1;
      }
    }
  } else {
    uint64_t sz64 = ((uint64_t)size + gran - 1u) & ~(uint64_t)(gran - 1u);
    if (sz64 > hi - lo) return HASHI_PSP_MEM_ERR_NOMEM;
    sz = (uint32_t)sz64;
    int high = (alloc_type == HASHI_PSP_MEM_HIGH || alloc_type == HASHI_PSP_MEM_HIGH_ALIGNED);
    for (uint32_t pass = 0; pass <= HASHI_PSP_MEMPART_MAX_BLOCKS; pass++) {
      uint32_t edge;
      if (pass == 0) {
        edge = high ? hi : lo;
      } else {
        const HashiPspMemBlock* b = &p->blocks[pass - 1];
        if (!b->used) continue;
        edge = high ? b->addr : b->addr + b->size;
      }
      uint32_t a;
      if (high) {
        if (edge < lo + sz) continue;
        a = (edge - sz) & ~(align - 1u);
        if (a < lo) continue;
      } else {
        uint64_t a64 = ((uint64_t)edge + align - 1u) & ~(uint64_t)(align - 1u);
        if (a64 + sz > hi) continue;
        a = (uint32_t)a64;
      }
      if (overlaps(p, a, sz)) continue;
      if (!found || (high ? a > at : a < at)) {
        at = a;
        found = 1;
      }
    }
  }

  if (!found) return HASHI_PSP_MEM_ERR_NOMEM;

  uint32_t slot = HASHI_PSP_MEMPART_MAX_BLOCKS;
  for (uint32_t i = 0; i < HASHI_PSP_MEMPART_MAX_BLOCKS; i++) {
    if (!p->blocks[i].used) {
      slot = i;
      break;
    }
  }
  if (slot == HASHI_PSP_MEMPART_MAX_BLOCKS) return HASHI_PSP_MEM_ERR_NOMEM;

  uint32_t gen = p->next_gen++;
  if (p->next_gen == 0 || p->next_gen >= 0x7FFFFu) p->next_gen = 1;
  uint32_t uid = (gen << 12) | (slot + 1u);

  HashiPspMemBlock* b = &p->blocks[slot];
  memset(b, 0, sizeof *b);
  b->used = 1;
  b->uid = uid;
  b->addr = at;
  b->size = sz;
  b->alloc_type = alloc_type;
  if (name) strncpy(b->name, name, sizeof b->name - 1);
  p->active_count++;
  return (int32_t)uid;
}

static HashiPspMemBlock* find_mut(HashiPspMemPart* p, uint32_t uid) {
  if (!p || !uid) return NULL;
  uint32_t slot = (uid & 0xFFFu);
  if (slot == 0 || slot > HASHI_PSP_MEMPART_MAX_BLOCKS) return NULL;
  HashiPspMemBlock* b = &p->blocks[slot - 1u];
  return (b->used && b->uid == uid) ? b : NULL;
}

const HashiPspMemBlock* hashi_psp_mempart_find(const HashiPspMemPart* p, uint32_t uid) {
  return find_mut((HashiPspMemPart*)p, uid);
}

int hashi_psp_mempart_free(HashiPspMemPart* p, uint32_t uid) {
  HashiPspMemBlock* b = find_mut(p, uid);
  if (!b) return HASHI_PSP_MEM_ERR_NOTFOUND;
  memset(b, 0, sizeof *b);
  if (p->active_count) p->active_count--;
  return HASHI_PSP_MEM_OK;
}

uint32_t hashi_psp_mempart_addr(const HashiPspMemPart* p, uint32_t uid) {
  const HashiPspMemBlock* b = hashi_psp_mempart_find(p, uid);
  return b ? b->addr : 0;
}

uint32_t hashi_psp_mempart_size(const HashiPspMemPart* p, uint32_t uid) {
  const HashiPspMemBlock* b = hashi_psp_mempart_find(p, uid);
  return b ? b->size : 0;
}

uint32_t hashi_psp_mempart_total_free(const HashiPspMemPart* p) {
  if (!p || p->base >= p->end) return 0;
  uint32_t used = 0;
  for (uint32_t i = 0; i < HASHI_PSP_MEMPART_MAX_BLOCKS; i++) {
    if (p->blocks[i].used) used += p->blocks[i].size;
  }
  uint32_t total = p->end - p->base;
  return used >= total ? 0 : total - used;
}

uint32_t hashi_psp_mempart_max_free(const HashiPspMemPart* p) {
  if (!p || p->base >= p->end) return 0;
  uint32_t starts[HASHI_PSP_MEMPART_MAX_BLOCKS];
  uint32_t ends[HASHI_PSP_MEMPART_MAX_BLOCKS];
  uint32_t n = 0;
  for (uint32_t i = 0; i < HASHI_PSP_MEMPART_MAX_BLOCKS; i++) {
    if (!p->blocks[i].used) continue;
    uint32_t s = p->blocks[i].addr;
    uint32_t e = s + p->blocks[i].size;
    uint32_t pos = n;
    while (pos > 0 && starts[pos - 1] > s) {
      starts[pos] = starts[pos - 1];
      ends[pos] = ends[pos - 1];
      pos--;
    }
    starts[pos] = s;
    ends[pos] = e;
    n++;
  }
  uint32_t cur = p->base;
  uint32_t best = 0;
  for (uint32_t i = 0; i < n; i++) {
    if (starts[i] > cur) {
      uint32_t gap = starts[i] - cur;
      if (gap > best) best = gap;
    }
    if (ends[i] > cur) cur = ends[i];
  }
  if (p->end > cur && p->end - cur > best) best = p->end - cur;
  return best;
}
