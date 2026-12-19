// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include <assert.h>
#include <hashi/psp_mempart.h>
#include <stdio.h>

int main(void) {
  HashiPspMemPart p;
  assert(hashi_psp_mempart_init(&p, 0x08900000u, 0x0A000000u, 0x100u) == HASHI_PSP_MEM_OK);
  uint32_t total = 0x0A000000u - 0x08900000u;
  assert(hashi_psp_mempart_total_free(&p) == total);
  assert(hashi_psp_mempart_max_free(&p) == total);

  /* LOW allocation rounds up to granule (0x100) */
  int32_t u1 = hashi_psp_mempart_alloc(&p, "low1", HASHI_PSP_MEM_LOW, 0x120u, 0);
  assert(u1 > 0);
  assert(hashi_psp_mempart_addr(&p, (uint32_t)u1) == 0x08900000u);
  assert(hashi_psp_mempart_size(&p, (uint32_t)u1) == 0x200u);

  /* HIGH allocation anchors at end */
  int32_t u2 = hashi_psp_mempart_alloc(&p, "high1", HASHI_PSP_MEM_HIGH, 0x1000u, 0);
  assert(u2 > 0);
  assert(hashi_psp_mempart_addr(&p, (uint32_t)u2) == 0x09FFF000u);

  /* LOW_ALIGNED respects power-of-two boundary */
  int32_t u3 = hashi_psp_mempart_alloc(&p, "align64k", HASHI_PSP_MEM_LOW_ALIGNED, 0x400u, 0x10000u);
  assert(u3 > 0);
  assert(hashi_psp_mempart_addr(&p, (uint32_t)u3) == 0x08910000u);

  /* Exact ADDR allocation in free gap succeeds; overlapping ADDR fails */
  int32_t u4 = hashi_psp_mempart_alloc(&p, "exact", HASHI_PSP_MEM_ADDR, 0x300u, 0x08904000u);
  assert(u4 > 0 && hashi_psp_mempart_addr(&p, (uint32_t)u4) == 0x08904000u);
  assert(hashi_psp_mempart_alloc(&p, "overlap", HASHI_PSP_MEM_ADDR, 0x100u, 0x08904100u) == HASHI_PSP_MEM_ERR_NOMEM);

  /* Non-power-of-two alignment fails */
  assert(hashi_psp_mempart_alloc(&p, "badalign", HASHI_PSP_MEM_LOW_ALIGNED, 0x100u, 300u) == HASHI_PSP_MEM_ERR_ALIGN);

  /* Free u1 and ensure next LOW reuses the bottom gap */
  assert(hashi_psp_mempart_free(&p, (uint32_t)u1) == HASHI_PSP_MEM_OK);
  assert(hashi_psp_mempart_free(&p, (uint32_t)u1) == HASHI_PSP_MEM_ERR_NOTFOUND);
  int32_t u5 = hashi_psp_mempart_alloc(&p, "reuse", HASHI_PSP_MEM_LOW, 0x100u, 0);
  assert(u5 > 0 && hashi_psp_mempart_addr(&p, (uint32_t)u5) == 0x08900000u);

  /* Clean up all blocks -> full free space restored */
  assert(hashi_psp_mempart_free(&p, (uint32_t)u2) == HASHI_PSP_MEM_OK);
  assert(hashi_psp_mempart_free(&p, (uint32_t)u3) == HASHI_PSP_MEM_OK);
  assert(hashi_psp_mempart_free(&p, (uint32_t)u4) == HASHI_PSP_MEM_OK);
  assert(hashi_psp_mempart_free(&p, (uint32_t)u5) == HASHI_PSP_MEM_OK);
  assert(hashi_psp_mempart_total_free(&p) == total);
  assert(hashi_psp_mempart_max_free(&p) == total);

  printf("hashi_psp_mempart: ok\n");
  return 0;
}
