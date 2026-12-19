// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
/*
 * hashi/psp_cso.h - clean-room random-access reader for PSP compressed ISO images.
 *
 * Supports CSO ("CISO", header 0x18, raw DEFLATE per block, v1 and v2) and
 * ZSO ("ZISO", LZ4 block per block). Includes self-contained RFC 1951 raw
 * DEFLATE and LZ4 block decoders with zero external dependencies.
 *
 * One reader instance is not thread safe (it maintains an internal LRU block
 * cache). Memory usage is bounded by the block index plus HASHI_PSP_CSO_CACHE_SLOTS
 * cached blocks and one scratch buffer.
 */
#ifndef HASHI_PSP_CSO_H
#define HASHI_PSP_CSO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
  HASHI_PSP_CSO_OK = 0,
  HASHI_PSP_CSO_E_ARG,
  HASHI_PSP_CSO_E_IO,
  HASHI_PSP_CSO_E_MAGIC,
  HASHI_PSP_CSO_E_HEADER,
  HASHI_PSP_CSO_E_INDEX,
  HASHI_PSP_CSO_E_TRUNC,
  HASHI_PSP_CSO_E_PREFIX,
  HASHI_PSP_CSO_E_MEM,
  HASHI_PSP_CSO_E_DATA
};

enum {
  HASHI_PSP_CSO_NONE = 0,
  HASHI_PSP_CSO_CSO = 1,
  HASHI_PSP_CSO_ZSO = 2
};

#define HASHI_PSP_CSO_HEADER_SIZE 24u
#define HASHI_PSP_CSO_MAX_BLOCKS (8u << 20)
#define HASHI_PSP_CSO_MAX_BLOCK_SIZE (1u << 17)
#define HASHI_PSP_CSO_CACHE_SLOTS 16

typedef struct HashiPspCso HashiPspCso;

/* Read exactly len bytes at off from the compressed container: 1 = ok, 0 = error/EOF. */
typedef int (*HashiPspCsoReadFn)(void* ctx, uint64_t off, void* buf, size_t len);
typedef void (*HashiPspCsoCloseFn)(void* ctx);

/* Identify container type from the first >= 8 bytes: CSO, ZSO, or NONE. */
int hashi_psp_cso_kind(const uint8_t* h, size_t n);

/* Open from a custom read callback. file_size is the full container size; avail is
 * the number of bytes currently readable (equal to file_size unless reading a prefix).
 * Validates the entire block index on open. On failure returns NULL and writes *err. */
HashiPspCso* hashi_psp_cso_open_cb(HashiPspCsoReadFn rd, void* ctx, HashiPspCsoCloseFn closefn,
                                   uint64_t file_size, uint64_t avail, int* err);
HashiPspCso* hashi_psp_cso_open_file(const char* path, int* err);
HashiPspCso* hashi_psp_cso_open_mem(const uint8_t* p, size_t n, uint64_t full_size, int* err);
void hashi_psp_cso_close(HashiPspCso* c);

uint64_t hashi_psp_cso_size(const HashiPspCso* c);
uint32_t hashi_psp_cso_block_size(const HashiPspCso* c);
int hashi_psp_cso_format(const HashiPspCso* c);

/* Read [off, off + len) from the virtual uncompressed ISO: 1 = ok, 0 = error. */
int hashi_psp_cso_read(HashiPspCso* c, uint64_t off, void* out, size_t len);
int hashi_psp_cso_overrun(const HashiPspCso* c);
const char* hashi_psp_cso_strerror(int err);

/* Standalone block codecs: return decompressed byte count (<= cap), or -1 on error. */
long hashi_psp_cso_inflate_raw(const uint8_t* in, size_t n, uint8_t* out, size_t cap);
long hashi_psp_cso_lz4_block(const uint8_t* in, size_t n, uint8_t* out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
