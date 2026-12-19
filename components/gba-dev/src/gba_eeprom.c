// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Native GBA cartridge serial EEPROM. See hashi_gba_eeprom.h for the contract and the PROVISIONAL list.
// Protocol (GBATEK "GBA Cart Backup EEPROM"): bit 0 of 16-bit accesses; request "11"=read / "10"=write, then a 6- or 14-bit
// address MSB first, then (write) 64 data bits MSB first, then one stop bit; a read answers with 4 dummy bits + 64 data bits.
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "hashi/gba_eeprom.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

enum { P_IDLE, P_TYPE, P_ADDR, P_RSTOP, P_WDATA, P_WSTOP, P_RESP, P_DISCARD, P_COUNT };
enum { T_NONE, T_ACTIVE, T_SUSPENDED };
enum { MAX_BYTES = 8192, MAX_PATH_BYTES = 1024, DUMMY_UNITS = 4, DMA_CHANNEL = 3, MAX_UNITS = 0x10000 };

// Everything the emulated chip is. Saved by save_state; bookkeeping outside this struct is not.
typedef struct Core {
  uint32_t capacity, write_cycles;
  uint8_t phase, tr_state, tr_channel, tr_dir, tr_width, req_type, type_bits;
  uint16_t bit_index;
  uint32_t tr_units_left, address;
  uint8_t block[8];
  uint64_t busy_until;
  uint8_t data[MAX_BYTES];
} Core;

struct HashiGbaEeprom {
  size_t rom_bytes;
  uint32_t cfg_capacity, cfg_write_cycles;
  Core c;
  uint64_t generation, flushed;
  HashiGbaEepromStats stats;
  char source[MAX_PATH_BYTES], working[MAX_PATH_BYTES];
  HashiGbaEepromLayout working_layout;
  size_t container_bytes;
  int (*replace)(const char*, const char*);
};

// ---------------------------------------------------------------- helpers
static unsigned addr_bits(const Core* c) { return c->capacity == HASHI_GBA_EEPROM_512 ? 6u : 14u; }
static size_t payload_bytes(const Core* c) { return c->capacity ? c->capacity : MAX_BYTES; }
static uint64_t sat_add(uint64_t a, uint64_t b) { return a > UINT64_MAX - b ? UINT64_MAX : a + b; }
static int uniform_fill(const uint8_t* p, size_t n) {
  if (!n) return 1;
  if (p[0] != 0x00 && p[0] != 0xff) return 0;
  for (size_t i = 1; i < n; i++) if (p[i] != p[0]) return 0;
  return 1;
}
static void proto_reset(Core* c) {
  c->phase = P_IDLE; c->req_type = 0; c->type_bits = 0; c->bit_index = 0; c->address = 0; memset(c->block, 0, sizeof c->block);
}
static void transfer_clear(Core* c) { c->tr_state = T_NONE; c->tr_channel = 0; c->tr_dir = 0; c->tr_width = 0; c->tr_units_left = 0; }
static int lock_capacity(HashiGbaEeprom* e, uint32_t capacity) {
  Core* c = &e->c;
  if (c->capacity == capacity) return 1;
  if (c->capacity) return 0;
  if (capacity == HASHI_GBA_EEPROM_512 && !uniform_fill(c->data + HASHI_GBA_EEPROM_512, MAX_BYTES - HASHI_GBA_EEPROM_512)) return 0;
  c->capacity = capacity;
  return 1;
}
static void block_reverse(uint8_t* p, size_t bytes) {
  for (size_t b = 0; b + 8 <= bytes; b += 8) for (unsigned i = 0; i < 4; i++) { uint8_t t = p[b + i]; p[b + i] = p[b + 7 - i]; p[b + 7 - i] = t; }
}

int hashi_gba_eeprom_selects(size_t rom_bytes, uint32_t address) {
  if ((address >> 24) != 0x0d) return 0;
  if (rom_bytes <= 0x1000000u) return 1;
  return (address & 0x00ffffffu) >= 0x00ffff00u;
}

HashiGbaEeprom* hashi_gba_eeprom_create(const HashiGbaEepromConfig* cfg) {
  if (!cfg || !cfg->rom_bytes || cfg->rom_bytes > 0x1ffff00u) return NULL; // GBATEK: ROM <= 32 MiB - 256 bytes with EEPROM
  if (cfg->capacity != HASHI_GBA_EEPROM_AUTO && cfg->capacity != HASHI_GBA_EEPROM_512 && cfg->capacity != HASHI_GBA_EEPROM_8K) return NULL;
  HashiGbaEeprom* e = calloc(1, sizeof *e);
  if (!e) return NULL;
  e->rom_bytes = cfg->rom_bytes; e->cfg_capacity = cfg->capacity;
  e->cfg_write_cycles = cfg->write_cycles ? cfg->write_cycles : HASHI_GBA_EEPROM_WRITE_CYCLES;
  e->c.capacity = cfg->capacity; e->c.write_cycles = e->cfg_write_cycles;
  memset(e->c.data, 0xff, sizeof e->c.data); // an unprogrammed chip reads as erased
  return e;
}
void hashi_gba_eeprom_destroy(HashiGbaEeprom* e) { free(e); }
unsigned hashi_gba_eeprom_capacity(const HashiGbaEeprom* e) { return e ? e->c.capacity : 0; }
int hashi_gba_eeprom_busy(const HashiGbaEeprom* e, uint64_t now) { return e && now < e->c.busy_until; }
const HashiGbaEepromStats* hashi_gba_eeprom_stats(const HashiGbaEeprom* e) { return e ? &e->stats : NULL; }
void hashi_gba_eeprom_reset(HashiGbaEeprom* e) {
  if (!e) return;
  proto_reset(&e->c); transfer_clear(&e->c); e->c.busy_until = 0;
}

// ---------------------------------------------------------------- protocol
// Consumes one bit that arrived in a TO_CHIP transfer. Returns 1, or -1 for a state that should be impossible.
static int consume_bit(HashiGbaEeprom* e, uint64_t now, unsigned bit) {
  Core* c = &e->c;
  switch (c->phase) {
    case P_DISCARD: return 1;
    case P_TYPE:
      c->type_bits = (uint8_t)((c->type_bits << 1) | bit);
      if (++c->bit_index == 2) {
        const uint8_t t = c->type_bits;
        c->type_bits = 0; c->bit_index = 0;
        if (t == 3) c->req_type = 1; else if (t == 2) c->req_type = 2;
        else { e->stats.bad_headers++; c->phase = P_DISCARD; return 1; }
        c->phase = P_ADDR; c->address = 0;
      }
      return 1;
    case P_ADDR:
      c->address = (c->address << 1) | bit;
      if (++c->bit_index == addr_bits(c)) {
        c->bit_index = 0;
        if (c->capacity == HASHI_GBA_EEPROM_8K) { if (c->address >> 10) e->stats.masked_addresses++; c->address &= 0x3ffu; } // only the low 10 bits are used (GBATEK)
        memset(c->block, 0, sizeof c->block);
        c->phase = c->req_type == 1 ? P_RSTOP : P_WDATA;
      }
      return 1;
    case P_RSTOP:
      if (bit) e->stats.stop_bit_ones++; // PROVISIONAL: the stop bit's value is ignored
      e->stats.read_requests++;
      c->phase = P_RESP; c->bit_index = 0;
      return 1;
    case P_WDATA:
      c->block[c->bit_index >> 3] |= (uint8_t)(bit << (7 - (c->bit_index & 7)));
      if (++c->bit_index == 64) { c->bit_index = 0; c->phase = P_WSTOP; }
      return 1;
    case P_WSTOP: {
      if (bit) e->stats.stop_bit_ones++; // PROVISIONAL
      uint8_t* dst = c->data + (size_t)c->address * 8;
      if (memcmp(dst, c->block, 8)) { memcpy(dst, c->block, 8); e->generation++; }
      c->busy_until = sat_add(now, c->write_cycles); // PROVISIONAL duration; data commits at the stop bit
      e->stats.writes_committed++;
      proto_reset(c);
      return 1;
    }
    default: e->stats.protocol_errors++; return -1; // P_IDLE / P_RESP cannot receive bits inside a TO_CHIP transfer
  }
}

int hashi_gba_eeprom_write(HashiGbaEeprom* e, uint64_t now, uint32_t address, unsigned width, uint32_t value) {
  if (!e) return -1;
  if (!hashi_gba_eeprom_selects(e->rom_bytes, address)) return 0;
  if (width != 2 || (address & 1)) { e->stats.bad_width++; return -1; }
  Core* c = &e->c;
  if (c->tr_state != T_ACTIVE) { e->stats.stray_writes++; return 1; }
  if (c->tr_dir != HASHI_GBA_EEPROM_TO_CHIP || !c->tr_units_left) { e->stats.protocol_errors++; return -1; }
  c->tr_units_left--;
  if (now < c->busy_until) { e->stats.ignored_busy_writes++; return 1; } // bits sent during a programming cycle are lost
  return consume_bit(e, now, value & 1u);
}

int hashi_gba_eeprom_read(HashiGbaEeprom* e, uint64_t now, uint32_t address, unsigned width, uint32_t* value) {
  if (!e || !value) return -1;
  if (!hashi_gba_eeprom_selects(e->rom_bytes, address)) return 0;
  if (width != 2 || (address & 1)) { e->stats.bad_width++; return -1; }
  Core* c = &e->c;
  const int ready = now >= c->busy_until;
  if (c->tr_state == T_ACTIVE && c->tr_dir == HASHI_GBA_EEPROM_FROM_CHIP) {
    if (!c->tr_units_left) { e->stats.protocol_errors++; return -1; }
    c->tr_units_left--;
    if (!ready) { e->stats.reads_while_busy++; *value = 0; return 1; }
    if (c->phase == P_RESP) {
      uint32_t bit = 0;
      if (c->bit_index >= DUMMY_UNITS) { const uint32_t d = c->bit_index - DUMMY_UNITS; bit = (c->data[(size_t)c->address * 8 + (d >> 3)] >> (7 - (d & 7))) & 1u; }
      *value = bit;
      if (++c->bit_index == HASHI_GBA_EEPROM_RESPONSE_UNITS) proto_reset(c);
      return 1;
    }
    e->stats.unexpected_reads++; *value = 1; // a response was read with no read request pending
    return 1;
  }
  *value = ready ? 1u : 0u; // status poll (PROVISIONAL: bits 1..15 read as 0)
  return 1;
}

// ---------------------------------------------------------------- transfer boundaries
int hashi_gba_eeprom_transfer_begin(HashiGbaEeprom* e, unsigned channel, HashiGbaEepromDir dir, unsigned width, uint32_t units) {
  if (!e) return 0;
  Core* c = &e->c;
  if (channel != DMA_CHANNEL || width != 2 || !units || units > MAX_UNITS || (dir != HASHI_GBA_EEPROM_TO_CHIP && dir != HASHI_GBA_EEPROM_FROM_CHIP) || c->tr_state == T_ACTIVE) {
    e->stats.transfers_rejected++; return 0;
  }
  if (c->tr_state == T_SUSPENDED) { e->stats.abandoned_transactions++; transfer_clear(c); proto_reset(c); } // a fresh begin replaces a suspended transfer
  c->tr_state = T_ACTIVE; c->tr_channel = (uint8_t)channel; c->tr_dir = (uint8_t)dir; c->tr_width = (uint8_t)width; c->tr_units_left = units;
  if (dir == HASHI_GBA_EEPROM_TO_CHIP) {
    if (c->phase == P_RESP) { e->stats.abandoned_transactions++; proto_reset(c); }          // new request: unread response dropped
    else if (c->phase != P_IDLE) { e->stats.short_transactions++; proto_reset(c); }
    if (!c->capacity) { // PROVISIONAL width inference from the request length: 9/73 -> 6-bit address, 17/81 -> 14-bit address
      const uint32_t cap = (units == 9 || units == 73) ? HASHI_GBA_EEPROM_512 : (units == 17 || units == 81) ? HASHI_GBA_EEPROM_8K : 0;
      if (!cap || !lock_capacity(e, cap)) { e->stats.protocol_errors++; c->phase = P_DISCARD; return 1; }
    }
    c->phase = P_TYPE;
  } else if (c->phase != P_IDLE && c->phase != P_RESP) {
    e->stats.short_transactions++; proto_reset(c);
  }
  return 1;
}

int hashi_gba_eeprom_transfer_resume(HashiGbaEeprom* e, unsigned channel, HashiGbaEepromDir dir, unsigned width, uint32_t units_left) {
  if (!e) return 0;
  Core* c = &e->c;
  if (c->tr_state != T_SUSPENDED || channel != c->tr_channel || (unsigned)dir != c->tr_dir || width != c->tr_width || units_left != c->tr_units_left) { e->stats.transfers_rejected++; return 0; }
  c->tr_state = T_ACTIVE;
  return 1;
}

int hashi_gba_eeprom_transfer_end(HashiGbaEeprom* e, unsigned channel, HashiGbaEepromEnd reason) {
  if (!e) return 0;
  Core* c = &e->c;
  if (c->tr_state == T_NONE || channel != c->tr_channel) { e->stats.transfers_rejected++; return 0; }
  if (reason == HASHI_GBA_EEPROM_END_SUSPENDED) {
    if (c->tr_state != T_ACTIVE) { e->stats.transfers_rejected++; return 0; }
    c->tr_state = T_SUSPENDED; // transaction and bit position are kept
    return 1;
  }
  if (reason == HASHI_GBA_EEPROM_END_CANCELLED || (reason == HASHI_GBA_EEPROM_END_COMPLETE && (c->tr_state != T_ACTIVE || c->tr_units_left))) {
    const int was_complete = reason == HASHI_GBA_EEPROM_END_COMPLETE;
    if (c->phase != P_IDLE) e->stats.cancelled_transactions++; // PROVISIONAL: a cancelled transaction is discarded
    transfer_clear(c); proto_reset(c);
    if (was_complete) e->stats.transfers_rejected++;
    return was_complete ? 0 : 1;
  }
  if (reason != HASHI_GBA_EEPROM_END_COMPLETE) { e->stats.transfers_rejected++; return 0; }
  const uint8_t dir = c->tr_dir;
  transfer_clear(c);
  if (dir == HASHI_GBA_EEPROM_TO_CHIP) {
    if (c->phase == P_DISCARD) proto_reset(c);
    else if (c->phase != P_IDLE && c->phase != P_RESP) { e->stats.short_transactions++; proto_reset(c); } // PROVISIONAL: a transfer that ends mid-request is dropped
  } else if (c->phase == P_RESP) { e->stats.short_transactions++; proto_reset(c); } // response read short of 68 units
  return 1;
}

// ---------------------------------------------------------------- images and dirty tracking
int hashi_gba_eeprom_load_image(HashiGbaEeprom* e, const uint8_t* bytes, size_t length, HashiGbaEepromLayout layout) {
  if (!e || !bytes || (layout != HASHI_GBA_EEPROM_TRANSFER_ORDER && layout != HASHI_GBA_EEPROM_BLOCK_LE64)) return HASHI_GBA_EEPROM_ERR_ARG;
  Core* c = &e->c;
  size_t payload;
  uint32_t lock = 0;
  if (c->capacity) {
    if (length < c->capacity) return HASHI_GBA_EEPROM_ERR_SIZE;
    payload = c->capacity;
  } else if (length == HASHI_GBA_EEPROM_512) { payload = length; lock = HASHI_GBA_EEPROM_512; }
  else if (length >= HASHI_GBA_EEPROM_8K) payload = HASHI_GBA_EEPROM_8K; // still unresolved
  else return HASHI_GBA_EEPROM_ERR_SIZE;
  if (length > payload && !uniform_fill(bytes + payload, length - payload)) return HASHI_GBA_EEPROM_ERR_SIZE; // would drop data
  uint8_t staged[MAX_BYTES];
  memcpy(staged, c->data, sizeof staged);
  memcpy(staged, bytes, payload);
  if (layout == HASHI_GBA_EEPROM_BLOCK_LE64) block_reverse(staged, payload);
  if (lock == HASHI_GBA_EEPROM_512) memset(staged + HASHI_GBA_EEPROM_512, 0xff, MAX_BYTES - HASHI_GBA_EEPROM_512);
  memcpy(c->data, staged, sizeof staged);
  if (lock) c->capacity = lock;
  proto_reset(c); transfer_clear(c); c->busy_until = 0;
  e->generation++;
  return HASHI_GBA_EEPROM_OK;
}

size_t hashi_gba_eeprom_export_image(const HashiGbaEeprom* e, uint8_t* out, size_t out_capacity, HashiGbaEepromLayout layout, size_t container_bytes) {
  if (!e || (layout != HASHI_GBA_EEPROM_TRANSFER_ORDER && layout != HASHI_GBA_EEPROM_BLOCK_LE64)) return 0;
  const size_t payload = payload_bytes(&e->c), total = container_bytes > payload ? container_bytes : payload;
  if (!out) return total;
  if (out_capacity < total) return 0;
  memcpy(out, e->c.data, payload);
  if (layout == HASHI_GBA_EEPROM_BLOCK_LE64) block_reverse(out, payload);
  memset(out + payload, 0, total - payload);
  return total;
}

int hashi_gba_eeprom_dirty(const HashiGbaEeprom* e, uint64_t* generation) {
  if (!e) return 0;
  if (generation) *generation = e->generation;
  return e->generation != e->flushed;
}
void hashi_gba_eeprom_mark_clean(HashiGbaEeprom* e, uint64_t generation) {
  if (e && generation <= e->generation && generation > e->flushed) e->flushed = generation;
}

// ---------------------------------------------------------------- state
enum { STATE_MAGIC = 0x4545474eu, STATE_VERSION = 1, STATE_HEADER = 56 };
static void put16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8)); }
static void put64(uint8_t* p, uint64_t v) { for (unsigned i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (i * 8)); }
static uint32_t get16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t get32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t get64(const uint8_t* p) { uint64_t v = 0; for (unsigned i = 0; i < 8; i++) v |= (uint64_t)p[i] << (i * 8); return v; }
static uint32_t crc32(const uint8_t* p, size_t n) {
  uint32_t crc = 0xffffffffu;
  for (size_t i = 0; i < n; i++) { crc ^= p[i]; for (unsigned k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u))); }
  return ~crc;
}
static size_t state_size_for(uint32_t capacity) { return STATE_HEADER + (capacity ? capacity : MAX_BYTES) + 4; }
size_t hashi_gba_eeprom_state_size(const HashiGbaEeprom* e) { return e ? state_size_for(e->c.capacity) : 0; }

size_t hashi_gba_eeprom_save_state(const HashiGbaEeprom* e, uint64_t now, uint8_t* out, size_t out_capacity) {
  if (!e || !out) return 0;
  const Core* c = &e->c;
  const size_t total = state_size_for(c->capacity), data_len = payload_bytes(c);
  if (out_capacity < total) return 0;
  memset(out, 0, total);
  put32(out, STATE_MAGIC); put16(out + 4, STATE_VERSION);
  put32(out + 8, c->capacity); put32(out + 12, c->write_cycles);
  out[16] = c->phase; out[17] = c->tr_state; out[18] = c->tr_channel; out[19] = c->tr_dir;
  out[20] = c->tr_width; out[21] = c->req_type; out[22] = c->type_bits;
  put16(out + 24, c->bit_index); put32(out + 28, c->tr_units_left); put32(out + 32, c->address);
  memcpy(out + 36, c->block, 8);
  uint64_t remaining = c->busy_until > now ? c->busy_until - now : 0; // remaining time, not an absolute clock value
  if (remaining > c->write_cycles) remaining = c->write_cycles;       // a clock that ran backwards cannot make a state the loader rejects
  put64(out + 44, remaining);
  put32(out + 52, (uint32_t)data_len);
  memcpy(out + STATE_HEADER, c->data, data_len);
  put32(out + total - 4, crc32(out, total - 4));
  return total;
}

HashiGbaEepromStatus hashi_gba_eeprom_load_state(HashiGbaEeprom* e, uint64_t now, const uint8_t* in, size_t length) {
  if (!e || !in) return HASHI_GBA_EEPROM_ERR_ARG;
  if (length < STATE_HEADER + 4 || get32(in) != STATE_MAGIC || get16(in + 4) != STATE_VERSION || get16(in + 6)) return HASHI_GBA_EEPROM_ERR_STATE;
  const uint32_t cap = get32(in + 8);
  if (cap != HASHI_GBA_EEPROM_AUTO && cap != HASHI_GBA_EEPROM_512 && cap != HASHI_GBA_EEPROM_8K) return HASHI_GBA_EEPROM_ERR_STATE;
  if (length != state_size_for(cap)) return HASHI_GBA_EEPROM_ERR_STATE;
  if (crc32(in, length - 4) != get32(in + length - 4)) return HASHI_GBA_EEPROM_ERR_STATE;
  if (e->cfg_capacity && cap != e->cfg_capacity) return HASHI_GBA_EEPROM_ERR_CAPACITY;
  if (e->c.capacity && cap != e->c.capacity) return HASHI_GBA_EEPROM_ERR_CAPACITY;
  if (get32(in + 12) != e->cfg_write_cycles || get32(in + 52) != (cap ? cap : MAX_BYTES)) return HASHI_GBA_EEPROM_ERR_STATE;
  if (in[23] || get16(in + 26)) return HASHI_GBA_EEPROM_ERR_STATE; // reserved bytes must be zero

  Core staged;
  memset(&staged, 0, sizeof staged);
  staged.capacity = cap; staged.write_cycles = get32(in + 12);
  staged.phase = in[16]; staged.tr_state = in[17]; staged.tr_channel = in[18]; staged.tr_dir = in[19]; staged.tr_width = in[20];
  staged.req_type = in[21]; staged.type_bits = in[22]; staged.bit_index = (uint16_t)get16(in + 24);
  staged.tr_units_left = get32(in + 28); staged.address = get32(in + 32); memcpy(staged.block, in + 36, 8);
  const uint64_t remaining = get64(in + 44);
  const size_t data_len = cap ? cap : MAX_BYTES;
  memset(staged.data, 0xff, sizeof staged.data);
  memcpy(staged.data, in + STATE_HEADER, data_len);

  if (staged.phase >= P_COUNT || staged.tr_state > T_SUSPENDED || staged.req_type > 2 || staged.type_bits > 3) return HASHI_GBA_EEPROM_ERR_STATE;
  if (remaining > staged.write_cycles) return HASHI_GBA_EEPROM_ERR_STATE;
  if (staged.tr_state == T_NONE) {
    if (staged.tr_channel || staged.tr_dir || staged.tr_width || staged.tr_units_left) return HASHI_GBA_EEPROM_ERR_STATE;
  } else if (staged.tr_channel != DMA_CHANNEL || staged.tr_width != 2 || (staged.tr_dir != HASHI_GBA_EEPROM_TO_CHIP && staged.tr_dir != HASHI_GBA_EEPROM_FROM_CHIP) || staged.tr_units_left > MAX_UNITS) return HASHI_GBA_EEPROM_ERR_STATE;
  const unsigned nb = staged.capacity == HASHI_GBA_EEPROM_512 ? 6u : 14u;
  const uint32_t blocks = staged.capacity == HASHI_GBA_EEPROM_512 ? 64u : 1024u;
  if (staged.phase != P_TYPE && staged.type_bits) return HASHI_GBA_EEPROM_ERR_STATE;
  const int mid_request = staged.phase >= P_TYPE && staged.phase <= P_WSTOP;
  if (mid_request && (staged.tr_state == T_NONE || staged.tr_dir != HASHI_GBA_EEPROM_TO_CHIP || !staged.capacity)) return HASHI_GBA_EEPROM_ERR_STATE;
  switch (staged.phase) {
    case P_IDLE: case P_DISCARD:
      if (staged.req_type || staged.bit_index || staged.address) return HASHI_GBA_EEPROM_ERR_STATE;
      break;
    case P_TYPE:
      if (staged.bit_index > 1 || staged.type_bits >= (1u << staged.bit_index) || staged.req_type || staged.address) return HASHI_GBA_EEPROM_ERR_STATE;
      break;
    case P_ADDR:
      if (staged.req_type == 0 || staged.bit_index >= nb || staged.address >= (1u << staged.bit_index)) return HASHI_GBA_EEPROM_ERR_STATE;
      break;
    case P_RSTOP:
      if (staged.req_type != 1 || staged.bit_index || staged.address >= blocks) return HASHI_GBA_EEPROM_ERR_STATE;
      break;
    case P_WDATA:
      if (staged.req_type != 2 || staged.bit_index >= 64 || staged.address >= blocks) return HASHI_GBA_EEPROM_ERR_STATE;
      break;
    case P_WSTOP:
      if (staged.req_type != 2 || staged.bit_index || staged.address >= blocks) return HASHI_GBA_EEPROM_ERR_STATE;
      break;
    case P_RESP:
      if (staged.req_type != 1 || !staged.capacity || staged.bit_index >= HASHI_GBA_EEPROM_RESPONSE_UNITS || staged.address >= blocks) return HASHI_GBA_EEPROM_ERR_STATE;
      if (staged.tr_state != T_NONE && staged.tr_dir != HASHI_GBA_EEPROM_FROM_CHIP) return HASHI_GBA_EEPROM_ERR_STATE;
      break;
    default: return HASHI_GBA_EEPROM_ERR_STATE;
  }
  if (staged.phase != P_WDATA && staged.phase != P_WSTOP) for (unsigned i = 0; i < 8; i++) if (staged.block[i]) return HASHI_GBA_EEPROM_ERR_STATE;

  // All checks passed: commit atomically.
  staged.busy_until = sat_add(now, remaining);
  const int changed = memcmp(staged.data, e->c.data, sizeof staged.data) != 0 || staged.capacity != e->c.capacity;
  e->c = staged;
  if (changed) e->generation++;
  return HASHI_GBA_EEPROM_OK;
}

// ---------------------------------------------------------------- layout recognition and files
static HashiGbaEepromStatus recognized(const uint8_t* image, size_t length, HashiGbaEepromLayout layout, HashiGbaEepromRecognize fn, void* user, int* ok) {
  uint8_t* copy = malloc(length ? length : 1);
  if (!copy) return HASHI_GBA_EEPROM_ERR_IO;
  memcpy(copy, image, length);
  if (layout == HASHI_GBA_EEPROM_BLOCK_LE64) block_reverse(copy, length);
  *ok = fn(user, copy, length) != 0;
  free(copy);
  return HASHI_GBA_EEPROM_OK;
}
HashiGbaEepromStatus hashi_gba_eeprom_probe_layout(const uint8_t* image, size_t length, HashiGbaEepromRecognize fn, void* user, HashiGbaEepromLayout* out) {
  if (!image || !fn || !out || !length) return HASHI_GBA_EEPROM_ERR_ARG;
  int a = 0, b = 0;
  HashiGbaEepromStatus s = recognized(image, length, HASHI_GBA_EEPROM_TRANSFER_ORDER, fn, user, &a);
  if (s == HASHI_GBA_EEPROM_OK) s = recognized(image, length, HASHI_GBA_EEPROM_BLOCK_LE64, fn, user, &b);
  if (s != HASHI_GBA_EEPROM_OK) return s;
  if (a && b) return HASHI_GBA_EEPROM_ERR_AMBIGUOUS;
  if (!a && !b) return HASHI_GBA_EEPROM_ERR_LAYOUT;
  *out = a ? HASHI_GBA_EEPROM_TRANSFER_ORDER : HASHI_GBA_EEPROM_BLOCK_LE64;
  return HASHI_GBA_EEPROM_OK;
}

static int default_replace(const char* temp, const char* destination) {
#ifdef _WIN32
  return MoveFileExA(temp, destination, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
  return rename(temp, destination) == 0;
#endif
}
static int same_file(const char* a, const char* b) {
  if (!strcmp(a, b)) return 1;
#ifndef _WIN32
  struct stat sa, sb;
  if (stat(a, &sa) == 0 && stat(b, &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino) return 1;
#endif
  return 0;
}
static int read_file(const char* path, uint8_t** out, size_t* length) {
  FILE* f = fopen(path, "rb"); // read-only
  if (!f) return 0;
  long size = -1;
  if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
  if (size < 0 || size > (1 << 20) || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
  uint8_t* buf = malloc(size ? (size_t)size : 1);
  if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) { free(buf); fclose(f); return 0; }
  fclose(f);
  *out = buf; *length = (size_t)size;
  return 1;
}
static int write_atomic(const char* path, const uint8_t* bytes, size_t length, int (*replace)(const char*, const char*)) {
  char temp[MAX_PATH_BYTES + 8];
  if (strlen(path) + 5 > sizeof temp) return 0;
  snprintf(temp, sizeof temp, "%s.tmp", path);
  FILE* f = fopen(temp, "wb");
  if (!f) return 0;
  int ok = fwrite(bytes, 1, length, f) == length;
  ok = (fflush(f) == 0) && ok;
  ok = (fclose(f) == 0) && ok;
  if (ok) ok = (replace ? replace : default_replace)(temp, path);
  if (!ok) remove(temp);
  return ok;
}
static int exists(const char* path) { FILE* f = fopen(path, "rb"); if (f) fclose(f); return f != NULL; }

HashiGbaEepromStatus hashi_gba_eeprom_attach_files(HashiGbaEeprom* e, const HashiGbaEepromFiles* files) {
  if (!e || !files || !files->working_path || !files->working_path[0] || strlen(files->working_path) >= MAX_PATH_BYTES) return HASHI_GBA_EEPROM_ERR_ARG;
  if (files->working_layout != HASHI_GBA_EEPROM_TRANSFER_ORDER && files->working_layout != HASHI_GBA_EEPROM_BLOCK_LE64) return HASHI_GBA_EEPROM_ERR_ARG;
  if (files->source_path && files->source_path[0]) {
    if (strlen(files->source_path) >= MAX_PATH_BYTES || (files->source_layout != HASHI_GBA_EEPROM_TRANSFER_ORDER && files->source_layout != HASHI_GBA_EEPROM_BLOCK_LE64)) return HASHI_GBA_EEPROM_ERR_ARG;
    if (same_file(files->source_path, files->working_path)) return HASHI_GBA_EEPROM_ERR_PROTECTED;
  }
  uint8_t* image = NULL;
  size_t length = 0;
  HashiGbaEepromStatus status = HASHI_GBA_EEPROM_OK;
  int create_working = 0;
  HashiGbaEepromLayout layout = files->working_layout;
  const char* from = files->working_path;
  if (!exists(files->working_path)) {
    if (!files->source_path || !files->source_path[0]) { // blank start: the first flush creates the working file
      snprintf(e->working, sizeof e->working, "%s", files->working_path); e->working_layout = files->working_layout; e->container_bytes = files->container_bytes; e->replace = files->replace; e->source[0] = 0;
      return HASHI_GBA_EEPROM_OK;
    }
    from = files->source_path; layout = files->source_layout; create_working = 1;
  }
  if (!read_file(from, &image, &length)) return HASHI_GBA_EEPROM_ERR_IO;
  if (create_working && files->recognize) { // refuse a source whose declared layout the game profile does not accept
    int ok = 0;
    status = recognized(image, length, layout, files->recognize, files->recognize_user, &ok);
    if (status == HASHI_GBA_EEPROM_OK && !ok) status = HASHI_GBA_EEPROM_ERR_LAYOUT;
  }
  if (status == HASHI_GBA_EEPROM_OK) status = (HashiGbaEepromStatus)hashi_gba_eeprom_load_image(e, image, length, layout);
  free(image);
  if (status != HASHI_GBA_EEPROM_OK) return status;
  snprintf(e->working, sizeof e->working, "%s", files->working_path);
  snprintf(e->source, sizeof e->source, "%s", files->source_path ? files->source_path : "");
  e->working_layout = files->working_layout; e->container_bytes = files->container_bytes; e->replace = files->replace;
  if (create_working) return hashi_gba_eeprom_flush(e);
  e->flushed = e->generation; // loaded from the working file: nothing to write
  return HASHI_GBA_EEPROM_OK;
}

HashiGbaEepromStatus hashi_gba_eeprom_flush(HashiGbaEeprom* e) {
  if (!e || !e->working[0]) return HASHI_GBA_EEPROM_ERR_ARG;
  if (e->source[0] && same_file(e->source, e->working)) return HASHI_GBA_EEPROM_ERR_PROTECTED;
  uint64_t generation = 0;
  const int dirty = hashi_gba_eeprom_dirty(e, &generation);
  if (!dirty && exists(e->working)) return HASHI_GBA_EEPROM_OK;
  const size_t total = hashi_gba_eeprom_export_image(e, NULL, 0, e->working_layout, e->container_bytes);
  uint8_t* buf = malloc(total ? total : 1);
  if (!buf) return HASHI_GBA_EEPROM_ERR_IO;
  HashiGbaEepromStatus status = HASHI_GBA_EEPROM_ERR_IO;
  if (hashi_gba_eeprom_export_image(e, buf, total, e->working_layout, e->container_bytes) == total && write_atomic(e->working, buf, total, e->replace)) {
    hashi_gba_eeprom_mark_clean(e, generation);
    status = HASHI_GBA_EEPROM_OK;
  }
  free(buf);
  return status;
}

int hashi_gba_eeprom_transfer_info(const HashiGbaEeprom* e,HashiGbaEepromTransfer* info){
  if(!e || !info)return 0;
  *info=(HashiGbaEepromTransfer){e->c.tr_state,e->c.tr_channel,e->c.tr_dir,e->c.tr_width,e->c.tr_units_left};return 1;
}
HashiGbaEepromStatus hashi_gba_eeprom_validate_state(const HashiGbaEeprom* e,uint64_t now,const uint8_t* data,size_t bytes){
  if(!e)return HASHI_GBA_EEPROM_ERR_ARG;
  HashiGbaEeprom staged=*e;return hashi_gba_eeprom_load_state(&staged,now,data,bytes);
}
