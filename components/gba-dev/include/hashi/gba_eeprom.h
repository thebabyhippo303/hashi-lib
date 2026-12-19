// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Native GBA cartridge serial EEPROM (512 bytes = 4 Kbit, 8 KB = 64 Kbit).
 *
 * Clean-room implementation from public hardware documentation (GBATEK). The device is a bit-serial protocol
 * state machine over bit 0 of 16-bit cartridge accesses at 0x0D000000 (see
 * hashi_gba_eeprom_selects). Protocol state, backing bytes and file handling are
 * separate: the first two never touch the filesystem.
 *
 * Time is the shared host clock `now` (CPU cycles), never wall clock.
 *
 * Items marked PROVISIONAL are policies or approximate figures that have no hardware
 * evidence behind them; they are not claims about real silicon:
 *   - the write duration (GBATEK: "ca. 108368 clock cycles"),
 *   - the value of bits 1..15 on reads and the busy value (GBATEK implies bit 0 = 0),
 *   - what happens to a partial transaction when its DMA transfer completes short,
 *     is cancelled, or the device is reset (GBATEK is silent),
 *   - ignoring the stop bit's value (some hosts send 1 as a stop bit),
 *   - writes committing at the stop bit (no torn-write model),
 *   - capacity auto-detection from DMA transfer lengths (GBATEK: no hardware
 *     detection exists; prefer an explicit capacity from the game profile).
 * All timing here is development-model timing, not qualified hardware timing. */

typedef struct HashiGbaEeprom HashiGbaEeprom;

enum {
  HASHI_GBA_EEPROM_AUTO = 0,           /* capacity unresolved until the first request or image fixes it (PROVISIONAL) */
  HASHI_GBA_EEPROM_512 = 512,
  HASHI_GBA_EEPROM_8K = 8192,
  HASHI_GBA_EEPROM_WRITE_CYCLES = 108368, /* PROVISIONAL default */
  HASHI_GBA_EEPROM_RESPONSE_UNITS = 68    /* 4 dummy bits + 64 data bits */
};

typedef enum HashiGbaEepromStatus {
  HASHI_GBA_EEPROM_OK = 0, HASHI_GBA_EEPROM_ERR_ARG, HASHI_GBA_EEPROM_ERR_IO, HASHI_GBA_EEPROM_ERR_SIZE,
  HASHI_GBA_EEPROM_ERR_LAYOUT,    /* no layout was recognised */
  HASHI_GBA_EEPROM_ERR_AMBIGUOUS, /* more than one layout was recognised; refusing to guess */
  HASHI_GBA_EEPROM_ERR_PROTECTED, /* would write to the source file */
  HASHI_GBA_EEPROM_ERR_STATE,     /* state blob rejected; device unchanged */
  HASHI_GBA_EEPROM_ERR_CAPACITY
} HashiGbaEepromStatus;

/* On-disk / in-memory image byte order of each 8-byte block.
 * TRANSFER_ORDER: first transmitted byte first (real-hardware dumps).
 * BLOCK_LE64:     each block is a little-endian 64-bit value, i.e. the bytes are in
 *                 reverse transfer order (reversed bit-order raw storage layout).
 * Callers always name the layout; nothing here guesses it on load. */
typedef enum HashiGbaEepromLayout { HASHI_GBA_EEPROM_TRANSFER_ORDER = 1, HASHI_GBA_EEPROM_BLOCK_LE64 = 2 } HashiGbaEepromLayout;

typedef enum HashiGbaEepromDir { HASHI_GBA_EEPROM_TO_CHIP = 1, HASHI_GBA_EEPROM_FROM_CHIP = 2 } HashiGbaEepromDir;
typedef enum HashiGbaEepromEnd {
  HASHI_GBA_EEPROM_END_COMPLETE = 1,  /* every unit was transferred */
  HASHI_GBA_EEPROM_END_SUSPENDED = 2, /* preempted; the in-flight transaction is kept and the transfer will be resumed */
  HASHI_GBA_EEPROM_END_CANCELLED = 3  /* disabled/aborted; the in-flight transaction is discarded */
} HashiGbaEepromEnd;

typedef struct HashiGbaEepromConfig {
  size_t rom_bytes;       /* cartridge ROM size; decides which 0x0D addresses are EEPROM */
  unsigned capacity;      /* HASHI_GBA_EEPROM_512, _8K or _AUTO */
  uint32_t write_cycles;  /* 0 = HASHI_GBA_EEPROM_WRITE_CYCLES (PROVISIONAL) */
} HashiGbaEepromConfig;

/* Diagnostic counters. Not part of saved state. */
typedef struct HashiGbaEepromStats {
  uint32_t read_requests, writes_committed;
  uint32_t bad_headers, stop_bit_ones, masked_addresses;
  uint32_t short_transactions, cancelled_transactions, abandoned_transactions;
  uint32_t ignored_busy_writes, reads_while_busy, unexpected_reads, stray_writes;
  uint32_t protocol_errors, bad_width, transfers_rejected;
} HashiGbaEepromStats;

/* Address decode. ROM <= 16 MiB: 0x0D000000-0x0DFFFFFF. Larger ROM: 0x0DFFFF00-0x0DFFFFFF.
 * Everything else (including the 0x0C ROM mirror) is not EEPROM and must keep reading ROM. */
int hashi_gba_eeprom_selects(size_t rom_bytes, uint32_t address);

HashiGbaEeprom* hashi_gba_eeprom_create(const HashiGbaEepromConfig*);
void hashi_gba_eeprom_destroy(HashiGbaEeprom*);

/* Device-callback shaped (hashi_gba_memory.h): 1 handled, 0 not an EEPROM address, -1 fault.
 * Only 16-bit accesses exist on this device; other widths fault. A write outside a begun
 * transfer is ignored and counted (GBATEK: manual STRH transfers do not work). A read outside
 * a begun FROM_CHIP transfer is a status poll: bit 0 = 1 when ready, 0 while busy. */
int hashi_gba_eeprom_read(HashiGbaEeprom*, uint64_t now, uint32_t address, unsigned width, uint32_t* value);
int hashi_gba_eeprom_write(HashiGbaEeprom*, uint64_t now, uint32_t address, unsigned width, uint32_t value);

/* Explicit transfer boundaries (host DMA engine). Only DMA channel 3 may reach the EEPROM.
 * begin:   a new transfer of `units` 16-bit units in `dir`. A new TO_CHIP transfer starts a new request and
 *          abandons an unread response. Rejected (0) if a transfer is already active.
 * resume:  continue a SUSPENDED transfer; channel, dir, width and units_left must match what was suspended.
 * end:     COMPLETE needs units_left == 0 (otherwise treated as CANCELLED and rejected).
 * All return 1 accepted / 0 rejected. */
int hashi_gba_eeprom_transfer_begin(HashiGbaEeprom*, unsigned channel, HashiGbaEepromDir, unsigned width, uint32_t units);
int hashi_gba_eeprom_transfer_resume(HashiGbaEeprom*, unsigned channel, HashiGbaEepromDir, unsigned width, uint32_t units_left);
int hashi_gba_eeprom_transfer_end(HashiGbaEeprom*, unsigned channel, HashiGbaEepromEnd);

/* Power-cycle style reset: protocol, transfer and busy state are cleared, data and capacity kept (PROVISIONAL). */
void hashi_gba_eeprom_reset(HashiGbaEeprom*);
/* Read-only host integration view; state 0=none,1=active,2=suspended. */
typedef struct HashiGbaEepromTransfer {unsigned state,channel,direction,width;uint32_t units_left;} HashiGbaEepromTransfer;
int hashi_gba_eeprom_transfer_info(const HashiGbaEeprom*,HashiGbaEepromTransfer*);
HashiGbaEepromStatus hashi_gba_eeprom_validate_state(const HashiGbaEeprom*,uint64_t now,const uint8_t*,size_t);

unsigned hashi_gba_eeprom_capacity(const HashiGbaEeprom*);          /* 0 while unresolved */
int hashi_gba_eeprom_busy(const HashiGbaEeprom*, uint64_t now);
const HashiGbaEepromStats* hashi_gba_eeprom_stats(const HashiGbaEeprom*);

/* ---- backing bytes ---- */
/* Image length must equal the capacity, or exceed it with a uniform 0x00 or 0xFF tail (a padded container).
 * With an unresolved capacity a 512-byte image fixes it to 512; an 8192-byte image does not decide. */
int hashi_gba_eeprom_load_image(HashiGbaEeprom*, const uint8_t* bytes, size_t length, HashiGbaEepromLayout);
/* Writes capacity bytes (8192 while unresolved), zero padded up to container_bytes. out == NULL returns the size. 0 on error. */
size_t hashi_gba_eeprom_export_image(const HashiGbaEeprom*, uint8_t* out, size_t out_capacity, HashiGbaEepromLayout, size_t container_bytes);
/* Dirty tracking. `generation` increases on every data change (and on load). mark_clean only clears
 * the dirty state if no newer change happened since `generation` was read. */
int hashi_gba_eeprom_dirty(const HashiGbaEeprom*, uint64_t* generation);
void hashi_gba_eeprom_mark_clean(HashiGbaEeprom*, uint64_t generation);

/* ---- serialization (pointer-free, versioned, little-endian, CRC-protected) ----
 * Includes protocol state, the in-flight transfer and the data. Busy time is stored as time remaining at `now`
 * and re-based on load. load validates everything into a staging copy first; on any error the device is untouched. */
size_t hashi_gba_eeprom_state_size(const HashiGbaEeprom*);
size_t hashi_gba_eeprom_save_state(const HashiGbaEeprom*, uint64_t now, uint8_t* out, size_t out_capacity); /* 0 on error */
HashiGbaEepromStatus hashi_gba_eeprom_load_state(HashiGbaEeprom*, uint64_t now, const uint8_t* in, size_t length);

/* ---- layout recognition and files (optional layer; the device above never uses the filesystem) ---- */
/* recognize() receives an image in TRANSFER_ORDER and returns non-zero if the game profile accepts it. */
typedef int (*HashiGbaEepromRecognize)(void* user, const uint8_t* transfer_order_image, size_t length);
/* Which layout makes the image recognisable? Exactly one -> OK; both -> AMBIGUOUS; none -> LAYOUT. */
HashiGbaEepromStatus hashi_gba_eeprom_probe_layout(const uint8_t* image, size_t length, HashiGbaEepromRecognize, void* user, HashiGbaEepromLayout* out);

typedef struct HashiGbaEepromFiles {
  const char* source_path;                 /* optional; opened read-only, never written, never replaced */
  HashiGbaEepromLayout source_layout;
  const char* working_path;                /* required; all writes go here */
  HashiGbaEepromLayout working_layout;
  size_t container_bytes;                  /* 0 = capacity; e.g. 8192 for an 8 KB container holding a 512-byte chip */
  HashiGbaEepromRecognize recognize;      /* optional; applied to the loaded source image */
  void* recognize_user;
  int (*replace)(const char* temp_path, const char* destination); /* NULL = rename (POSIX) / MoveFileEx (Windows) */
} HashiGbaEepromFiles;
/* If the working file exists it is loaded (the source is not consulted). Otherwise it is created from the source
 * (converting layout when they differ) or, with no source, from the current image on the first flush. */
HashiGbaEepromStatus hashi_gba_eeprom_attach_files(HashiGbaEeprom*, const HashiGbaEepromFiles*);
/* Writes the working file (temp file + replace) if dirty. Refuses to write over the source. */
HashiGbaEepromStatus hashi_gba_eeprom_flush(HashiGbaEeprom*);

#ifdef __cplusplus
}
#endif
