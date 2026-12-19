// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include <assert.h>
#include <hashi/psp_cso.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wr64(uint8_t* p, uint64_t v) {
  wr32(p, (uint32_t)v);
  wr32(p + 4, (uint32_t)(v >> 32));
}

int main(void) {
  /* 1. Raw DEFLATE stored block (BTYPE=00) + fixed Huffman block (BTYPE=01). */
  {
    const char* msg = "Hello Hashi CSO!";
    uint8_t zbuf[64];
    size_t mlen = strlen(msg);
    zbuf[0] = 0x01; /* BFINAL=1, BTYPE=00 */
    zbuf[1] = (uint8_t)mlen; zbuf[2] = 0;
    zbuf[3] = (uint8_t)~mlen; zbuf[4] = 0xFF;
    memcpy(zbuf + 5, msg, mlen);
    uint8_t out[64];
    long r = hashi_psp_cso_inflate_raw(zbuf, 5 + mlen, out, sizeof out);
    assert(r == (long)mlen);
    assert(memcmp(out, msg, mlen) == 0);
  }
  /* Fixed Huffman "hello hello" (RFC 1951 BTYPE=01) */
  {
    static const uint8_t defl_hello[] = { 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x00, 0x91, 0x00 };
    uint8_t out[32];
    long r = hashi_psp_cso_inflate_raw(defl_hello, sizeof defl_hello, out, sizeof out);
    assert(r == 11);
    assert(memcmp(out, "hello hello", 11) == 0);
  }

  /* 2. LZ4 block decoder: 4 literals "ABCD" + match offset 4 len 8 -> "ABCDABCDABCD". */
  {
    static const uint8_t lz4_in[] = { 0x44, 'A', 'B', 'C', 'D', 0x04, 0x00 };
    uint8_t out[32];
    long r = hashi_psp_cso_lz4_block(lz4_in, sizeof lz4_in, out, sizeof out);
    assert(r == 12);
    assert(memcmp(out, "ABCDABCDABCD", 12) == 0);
  }

  /* 3. Build a 3-block CSO container in memory:
   *    block 0: raw (bit 31 set)
   *    block 1: compressed via raw DEFLATE stored block (2048 bytes of 0x5A)
   *    block 2: zero-length (all zeros) */
  {
    const uint32_t bs = 2048;
    const uint32_t nblk = 3;
    const uint32_t hdr_and_idx = HASHI_PSP_CSO_HEADER_SIZE + 4 * (nblk + 1);
    uint8_t b0[2048];
    for (size_t i = 0; i < bs; i++) b0[i] = (uint8_t)(i * 7 + 3);

    uint8_t b1_comp[5 + 2048];
    b1_comp[0] = 0x01;
    b1_comp[1] = (uint8_t)(bs & 0xFF); b1_comp[2] = (uint8_t)(bs >> 8);
    b1_comp[3] = (uint8_t)(~bs & 0xFF); b1_comp[4] = (uint8_t)((~bs >> 8) & 0xFF);
    memset(b1_comp + 5, 0x5A, bs);

    size_t total_file = hdr_and_idx + sizeof b0 + sizeof b1_comp;
    uint8_t* img = (uint8_t*)calloc(1, total_file);
    assert(img != NULL);
    memcpy(img, "CISO", 4);
    wr32(img + 4, HASHI_PSP_CSO_HEADER_SIZE);
    wr64(img + 8, (uint64_t)nblk * bs);
    wr32(img + 16, bs);
    img[20] = 1; /* version 1 */
    img[21] = 0; /* align shift 0 */

    uint32_t off0 = hdr_and_idx;
    uint32_t off1 = off0 + (uint32_t)sizeof b0;
    uint32_t off2 = off1 + (uint32_t)sizeof b1_comp;
    uint32_t off3 = off2; /* block 2 zero-length -> zero block */
    wr32(img + 24 + 0, off0 | 0x80000000u);
    wr32(img + 24 + 4, off1);
    wr32(img + 24 + 8, off2);
    wr32(img + 24 + 12, off3);
    memcpy(img + off0, b0, sizeof b0);
    memcpy(img + off1, b1_comp, sizeof b1_comp);

    assert(hashi_psp_cso_kind(img, total_file) == HASHI_PSP_CSO_CSO);
    int err = -1;
    HashiPspCso* c = hashi_psp_cso_open_mem(img, total_file, total_file, &err);
    assert(c != NULL && err == HASHI_PSP_CSO_OK);
    assert(hashi_psp_cso_size(c) == (uint64_t)nblk * bs);
    assert(hashi_psp_cso_block_size(c) == bs);
    assert(hashi_psp_cso_format(c) == HASHI_PSP_CSO_CSO);

    /* Read spanning across all 3 blocks */
    uint8_t got[6144];
    assert(hashi_psp_cso_read(c, 0, got, sizeof got) == 1);
    assert(memcmp(got, b0, 2048) == 0);
    for (size_t i = 2048; i < 4096; i++) assert(got[i] == 0x5A);
    for (size_t i = 4096; i < 6144; i++) assert(got[i] == 0x00);

    /* Unaligned cross-block read */
    uint8_t sub[16];
    assert(hashi_psp_cso_read(c, 2040, sub, sizeof sub) == 1);
    assert(memcmp(sub, b0 + 2040, 8) == 0);
    for (size_t i = 8; i < 16; i++) assert(sub[i] == 0x5A);

    /* Out of bounds fails cleanly */
    assert(hashi_psp_cso_read(c, 6140, sub, 8) == 0);
    hashi_psp_cso_close(c);

    /* Prefix overrun detection */
    HashiPspCso* pref = hashi_psp_cso_open_mem(img, off1, total_file, &err);
    assert(pref != NULL && err == HASHI_PSP_CSO_OK);
    assert(hashi_psp_cso_read(pref, 0, sub, 8) == 1);
    assert(hashi_psp_cso_overrun(pref) == 0);
    assert(hashi_psp_cso_read(pref, 2048, sub, 8) == 0);
    assert(hashi_psp_cso_overrun(pref) == 1);
    hashi_psp_cso_close(pref);
    free(img);
  }

  /* 4. ZSO container with LZ4-compressed 2048-byte block of 0xAB. */
  {
    const uint32_t bs = 2048;
    const uint32_t hdr_and_idx = HASHI_PSP_CSO_HEADER_SIZE + 8;
    /* LZ4: 1 literal 0xAB, then match offset=1 len=2047 (ml-4 = 2043 = 15 + 7*255 + 243) */
    uint8_t lz4blk[32];
    size_t k = 0;
    lz4blk[k++] = 0x1F; /* lit=1, ml=15 */
    lz4blk[k++] = 0xAB;
    lz4blk[k++] = 0x01; lz4blk[k++] = 0x00; /* offset = 1 */
    int rem = 2047 - 4 - 15;
    while (rem >= 255) { lz4blk[k++] = 255; rem -= 255; }
    lz4blk[k++] = (uint8_t)rem;

    size_t fsz = hdr_and_idx + k;
    uint8_t* img = (uint8_t*)calloc(1, fsz);
    assert(img != NULL);
    memcpy(img, "ZISO", 4);
    wr32(img + 4, HASHI_PSP_CSO_HEADER_SIZE);
    wr64(img + 8, bs);
    wr32(img + 16, bs);
    img[20] = 1;
    img[21] = 0;
    wr32(img + 24, hdr_and_idx);
    wr32(img + 28, (uint32_t)fsz);
    memcpy(img + hdr_and_idx, lz4blk, k);

    assert(hashi_psp_cso_kind(img, fsz) == HASHI_PSP_CSO_ZSO);
    int err = -1;
    HashiPspCso* z = hashi_psp_cso_open_mem(img, fsz, fsz, &err);
    assert(z != NULL && err == HASHI_PSP_CSO_OK);
    assert(hashi_psp_cso_format(z) == HASHI_PSP_CSO_ZSO);
    uint8_t got[2048];
    assert(hashi_psp_cso_read(z, 0, got, sizeof got) == 1);
    for (size_t i = 0; i < sizeof got; i++) assert(got[i] == 0xAB);
    hashi_psp_cso_close(z);
    free(img);
  }

  printf("hashi_psp_cso: ok\n");
  return 0;
}
