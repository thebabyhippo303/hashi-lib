// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
/*
 * hashi/ps2_iso.h - clean-room ECMA-119 ISO9660 disc image reader for PS2 images.
 *
 * Reads 2048-byte user-data sectors, validates Primary Volume Descriptor (sector 16)
 * completeness (refusing truncated images), caches directory sectors and memoizes
 * path resolutions. Handles case-insensitive names, optional "cdrom0:" prefix,
 * forward/back slashes, and ISO9660 ";version" suffixes. Large-file safe (> 4 GB).
 */
#ifndef HASHI_PS2_ISO_H
#define HASHI_PS2_ISO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HASHI_PS2_ISO_SECTOR 2048u
#define HASHI_PS2_ISO_INCOMPLETE "the disc image is incomplete"

typedef struct HashiPs2Iso HashiPs2Iso;

/* Optional custom sector source callback: returns bytes read (<= count*2048), or < 0 on I/O error. */
typedef int (*HashiPs2IsoReadFn)(void* ctx, uint32_t lsn, uint32_t count, uint8_t* out);
typedef void (*HashiPs2IsoCloseFn)(void* ctx);

/* Open a plain 2048-byte-sector ISO9660 file from disk.
 * On failure returns NULL; if incomplete != NULL, sets *incomplete = 1 when the file
 * is shorter than the volume size declared in its Primary Volume Descriptor. */
HashiPs2Iso* hashi_ps2_iso_open(const char* path);
HashiPs2Iso* hashi_ps2_iso_open_ex(const char* path, int* incomplete, char* why, size_t why_cap);

/* Open an ISO9660 image backed by a borrowed memory buffer (must outlive the reader). */
HashiPs2Iso* hashi_ps2_iso_open_mem(const uint8_t* data, uint64_t bytes, int* incomplete, char* why, size_t why_cap);

/* Open an ISO9660 image backed by a custom sector-reading callback. */
HashiPs2Iso* hashi_ps2_iso_open_cb(HashiPs2IsoReadFn rd, void* ctx, HashiPs2IsoCloseFn closefn,
                                   uint64_t total_bytes, int* incomplete, char* why, size_t why_cap);

void hashi_ps2_iso_close(HashiPs2Iso* iso);

/* Total 2048-byte sectors declared in the Primary Volume Descriptor. */
uint32_t hashi_ps2_iso_sectors(const HashiPs2Iso* iso);

/* Read `count` 2048-byte sectors starting at `lsn` into `dst`.
 * Bytes past the end of the image are zero-filled. Returns 0 on success, -1 on error. */
int hashi_ps2_iso_read(HashiPs2Iso* iso, uint32_t lsn, uint32_t count, uint8_t* dst);

/* Resolve a path (e.g. "cdrom0:\\SYSTEM.CNF;1" or "/DATA/FILE.BIN") to its start LSN and byte size.
 * Returns 0 on success, -1 if not found or invalid. */
int hashi_ps2_iso_find(HashiPs2Iso* iso, const char* path, uint32_t* lsn, uint32_t* size);

#ifdef __cplusplus
}
#endif

#endif
