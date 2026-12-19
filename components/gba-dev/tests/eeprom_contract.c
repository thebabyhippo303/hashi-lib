// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Contract test for the native GBA cartridge EEPROM. Synthetic data only; no game files are required.
// Optional real-save check: set HASHI_EEPROM_TEST_SAVE to a (working copy of a) 8192-byte GBA EEPROM save container.
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#undef NDEBUG
#include "hashi/gba_eeprom.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#define ROM16 0x1000000u
#define BASE 0x0d000000u
#define TO HASHI_GBA_EEPROM_TO_CHIP
#define FROM HASHI_GBA_EEPROM_FROM_CHIP
#define COMPLETE HASHI_GBA_EEPROM_END_COMPLETE
#define SUSPENDED HASHI_GBA_EEPROM_END_SUSPENDED
#define CANCELLED HASHI_GBA_EEPROM_END_CANCELLED
#define WCY HASHI_GBA_EEPROM_WRITE_CYCLES
static const uint64_t GAME_BLOCK = 0x6861736869747374ull; // synthetic test block, in transfer order ("hashitst")

typedef struct Bits { uint8_t v[128]; int n; } Bits;
static void put(Bits* b, uint64_t value, int count) { for (int i = count - 1; i >= 0; i--) b->v[b->n++] = (uint8_t)((value >> i) & 1); }
static Bits read_request(unsigned abits, unsigned addr, unsigned stop) { Bits b = {{0}, 0}; put(&b, 3, 2); put(&b, addr, (int)abits); put(&b, stop, 1); return b; }
static Bits write_request(unsigned abits, unsigned addr, uint64_t data, unsigned stop) { Bits b = {{0}, 0}; put(&b, 2, 2); put(&b, addr, (int)abits); put(&b, data, 64); put(&b, stop, 1); return b; }

static HashiGbaEeprom* make(unsigned capacity) {
  HashiGbaEepromConfig cfg = {ROM16, capacity, 0};
  HashiGbaEeprom* e = hashi_gba_eeprom_create(&cfg);
  assert(e);
  return e;
}
// Sends bits [from, to) of `b` inside one transfer already begun by the caller.
static void push(HashiGbaEeprom* e, uint64_t now, const Bits* b, int from, int to) {
  for (int i = from; i < to; i++) assert(hashi_gba_eeprom_write(e, now, BASE + (unsigned)(i & 0xff) * 2, 2, b->v[i]) == 1);
}
static int send(HashiGbaEeprom* e, uint64_t now, const Bits* b, HashiGbaEepromEnd end) {
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, (uint32_t)b->n));
  push(e, now, b, 0, b->n);
  return hashi_gba_eeprom_transfer_end(e, 3, end);
}
static uint64_t recv(HashiGbaEeprom* e, uint64_t now) {
  assert(hashi_gba_eeprom_transfer_begin(e, 3, FROM, 2, HASHI_GBA_EEPROM_RESPONSE_UNITS));
  uint64_t data = 0;
  for (int i = 0; i < HASHI_GBA_EEPROM_RESPONSE_UNITS; i++) {
    uint32_t v = 99;
    assert(hashi_gba_eeprom_read(e, now, BASE + (unsigned)i * 2, 2, &v) == 1 && v <= 1);
    if (i < 4) assert(v == 0); // dummy bits
    else data = (data << 1) | v;
  }
  assert(hashi_gba_eeprom_transfer_end(e, 3, COMPLETE));
  return data;
}
static uint64_t block_at(HashiGbaEeprom* e, unsigned block) { // from the TRANSFER_ORDER export
  uint8_t img[8192];
  size_t n = hashi_gba_eeprom_export_image(e, img, sizeof img, HASHI_GBA_EEPROM_TRANSFER_ORDER, 0);
  assert(n >= (block + 1) * 8);
  uint64_t v = 0;
  for (unsigned i = 0; i < 8; i++) v = (v << 8) | img[block * 8 + i];
  return v;
}
static unsigned poll(HashiGbaEeprom* e, uint64_t now) { uint32_t v = 99; assert(hashi_gba_eeprom_read(e, now, BASE, 2, &v) == 1); return v; }

static void test_selects_and_create(void) {
  assert(hashi_gba_eeprom_selects(ROM16, 0x0d000000) && hashi_gba_eeprom_selects(ROM16, 0x0dfffffe) && hashi_gba_eeprom_selects(ROM16, 0x0d123456));
  assert(!hashi_gba_eeprom_selects(ROM16, 0x08000000) && !hashi_gba_eeprom_selects(ROM16, 0x09000000) && !hashi_gba_eeprom_selects(ROM16, 0x0a000000));
  assert(!hashi_gba_eeprom_selects(ROM16, 0x0b000000) && !hashi_gba_eeprom_selects(ROM16, 0x0c000000) && !hashi_gba_eeprom_selects(ROM16, 0x0e000000));
  assert(hashi_gba_eeprom_selects(0x400000, 0x0d000000)); // small ROM: whole window
  assert(!hashi_gba_eeprom_selects(ROM16 + 1, 0x0d000000) && !hashi_gba_eeprom_selects(ROM16 + 1, 0x0dfffeff));
  assert(hashi_gba_eeprom_selects(ROM16 + 1, 0x0dffff00) && hashi_gba_eeprom_selects(ROM16 + 1, 0x0dfffffe) && !hashi_gba_eeprom_selects(ROM16 + 1, 0x0c000000));
  HashiGbaEepromConfig bad = {0x1ffff01u, 512, 0};
  assert(!hashi_gba_eeprom_create(&bad)); // GBATEK: ROM is limited to 32 MiB - 256 bytes with EEPROM
  bad.rom_bytes = 0; assert(!hashi_gba_eeprom_create(&bad));
  bad.rom_bytes = ROM16; bad.capacity = 1024; assert(!hashi_gba_eeprom_create(&bad));
  assert(!hashi_gba_eeprom_create(NULL));
}

static void test_512_and_busy(void) {
  HashiGbaEeprom* e = make(512);
  assert(hashi_gba_eeprom_capacity(e) == 512);
  Bits w = write_request(6, 5, GAME_BLOCK, 0);
  assert(w.n == 73);
  assert(send(e, 1000, &w, COMPLETE));
  assert(hashi_gba_eeprom_stats(e)->writes_committed == 1);
  assert(hashi_gba_eeprom_busy(e, 1000) && hashi_gba_eeprom_busy(e, 1000 + WCY - 1) && !hashi_gba_eeprom_busy(e, 1000 + WCY));
  assert(poll(e, 1001) == 0 && poll(e, 1000 + WCY - 1) == 0 && poll(e, 1000 + WCY) == 1 && poll(e, 5000000) == 1);
  assert(block_at(e, 5) == GAME_BLOCK);
  uint8_t img[512];
  assert(hashi_gba_eeprom_export_image(e, img, sizeof img, HASHI_GBA_EEPROM_BLOCK_LE64, 0) == 512);
  assert(memcmp(img + 40, "tstihsah", 8) == 0); // the same bytes as stored in the little endian save layout
  Bits r = read_request(6, 5, 0);
  assert(r.n == 9);
  assert(send(e, 200000, &r, COMPLETE));
  assert(recv(e, 200000) == GAME_BLOCK);
  assert(hashi_gba_eeprom_stats(e)->read_requests == 1);
  // untouched blocks read as erased
  r = read_request(6, 63, 0);
  assert(send(e, 300000, &r, COMPLETE) && recv(e, 300000) == 0xffffffffffffffffull);
  // boundary block 63 write/read
  w = write_request(6, 63, 0x0123456789abcdefull, 0);
  assert(send(e, 400000, &w, COMPLETE));
  r = read_request(6, 63, 0);
  assert(send(e, 400000 + WCY, &r, COMPLETE) && recv(e, 400000 + WCY) == 0x0123456789abcdefull);
  assert(block_at(e, 5) == GAME_BLOCK);
  hashi_gba_eeprom_destroy(e);
}

static void test_8k(void) {
  HashiGbaEeprom* e = make(8192);
  Bits w = write_request(14, 1023, 0xdeadbeefcafef00dull, 0), w0 = write_request(14, 0, 0x1122334455667788ull, 0);
  assert(w.n == 81);
  assert(send(e, 0, &w, COMPLETE) && send(e, WCY, &w0, COMPLETE));
  Bits r = read_request(14, 1023, 0);
  assert(r.n == 17);
  assert(send(e, 3 * WCY, &r, COMPLETE) && recv(e, 3 * WCY) == 0xdeadbeefcafef00dull);
  r = read_request(14, 0, 0);
  assert(send(e, 3 * WCY, &r, COMPLETE) && recv(e, 3 * WCY) == 0x1122334455667788ull);
  // only the low 10 address bits are used; the high 4 are masked and counted
  Bits wm = write_request(14, 0x3c05, 0xa5a5a5a5a5a5a5a5ull, 0);
  assert(send(e, 4 * WCY, &wm, COMPLETE));
  assert(hashi_gba_eeprom_stats(e)->masked_addresses == 1 && block_at(e, 5) == 0xa5a5a5a5a5a5a5a5ull);
  assert(hashi_gba_eeprom_export_image(e, NULL, 0, HASHI_GBA_EEPROM_TRANSFER_ORDER, 0) == 8192);
  hashi_gba_eeprom_destroy(e);
}

static void test_stop_bit_and_headers(void) {
  HashiGbaEeprom* e = make(512);
  Bits w = write_request(6, 7, GAME_BLOCK, 1); // some hosts send a stop bit of 1 for read requests; value must not matter
  assert(send(e, 0, &w, COMPLETE) && block_at(e, 7) == GAME_BLOCK);
  Bits r = read_request(6, 7, 1);
  assert(send(e, WCY, &r, COMPLETE) && recv(e, WCY) == GAME_BLOCK);
  assert(hashi_gba_eeprom_stats(e)->stop_bit_ones == 2);
  // invalid header "01": the rest of the transfer is discarded and nothing changes
  Bits bad = write_request(6, 9, 0x1111111111111111ull, 0);
  bad.v[0] = 0; bad.v[1] = 1;
  assert(send(e, 2 * WCY, &bad, COMPLETE));
  assert(hashi_gba_eeprom_stats(e)->bad_headers == 1 && block_at(e, 9) == 0xffffffffffffffffull && !hashi_gba_eeprom_busy(e, 2 * WCY));
  bad.v[0] = 0; bad.v[1] = 0;
  assert(send(e, 2 * WCY, &bad, COMPLETE) && hashi_gba_eeprom_stats(e)->bad_headers == 2);
  w = write_request(6, 9, 0x2222222222222222ull, 0);
  assert(send(e, 2 * WCY, &w, COMPLETE) && block_at(e, 9) == 0x2222222222222222ull);
  hashi_gba_eeprom_destroy(e);
}

static void test_partial_transfers(void) {
  HashiGbaEeprom* e = make(512);
  const HashiGbaEepromStats* s = hashi_gba_eeprom_stats(e);
  uint64_t t = 0;
#define NEXT (t += 2 * WCY)
  Bits w = write_request(6, 9, GAME_BLOCK, 0);
  // preemption: suspend keeps the half-received transaction; resume must match exactly
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 73));
  push(e, t, &w, 0, 40);
  assert(hashi_gba_eeprom_transfer_end(e, 3, SUSPENDED));
  assert(poll(e, t + 10) == 1 && s->stray_writes == 0); // a CPU status poll in between
  assert(hashi_gba_eeprom_write(e, t + 10, BASE, 2, 1) == 1 && s->stray_writes == 1); // a stray write while suspended is ignored
  assert(!hashi_gba_eeprom_transfer_resume(e, 3, TO, 2, 34) && !hashi_gba_eeprom_transfer_resume(e, 3, FROM, 2, 33) && !hashi_gba_eeprom_transfer_resume(e, 2, TO, 2, 33));
  assert(hashi_gba_eeprom_transfer_resume(e, 3, TO, 2, 33));
  push(e, t + 20, &w, 40, 73);
  assert(hashi_gba_eeprom_transfer_end(e, 3, COMPLETE) && block_at(e, 9) == GAME_BLOCK && s->short_transactions == 0);
  // cancellation discards the partial transaction and nothing leaks into the next one
  Bits w2 = write_request(6, 10, 0x0f0f0f0f0f0f0f0full, 0);
  NEXT;
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 73));
  push(e, t, &w2, 0, 40);
  assert(hashi_gba_eeprom_transfer_end(e, 3, CANCELLED) && s->cancelled_transactions == 1 && block_at(e, 10) == 0xffffffffffffffffull);
  assert(!hashi_gba_eeprom_transfer_end(e, 3, CANCELLED)); // nothing active
  assert(send(e, t, &w2, COMPLETE) && block_at(e, 10) == 0x0f0f0f0f0f0f0f0full);
  // a transfer that completes mid-request is dropped as short (PROVISIONAL policy)
  Bits w3 = write_request(6, 11, 0x3333333333333333ull, 0);
  NEXT;
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 40));
  push(e, t, &w3, 0, 40);
  assert(hashi_gba_eeprom_transfer_end(e, 3, COMPLETE) && s->short_transactions == 1 && block_at(e, 11) == 0xffffffffffffffffull);
  // COMPLETE claimed with units outstanding is a host error: rejected and the transaction is discarded
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 73));
  push(e, t, &w3, 0, 10);
  assert(!hashi_gba_eeprom_transfer_end(e, 3, COMPLETE));
  assert(send(e, t, &w3, COMPLETE) && block_at(e, 11) == 0x3333333333333333ull);
  // begin while a transfer is active is rejected; begin over a suspended one abandons it
  NEXT;
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 73));
  assert(!hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 73));
  assert(hashi_gba_eeprom_transfer_end(e, 3, CANCELLED));
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 73));
  push(e, t, &w3, 0, 20);
  assert(hashi_gba_eeprom_transfer_end(e, 3, SUSPENDED));
  const uint32_t before = s->abandoned_transactions;
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 9));
  assert(s->abandoned_transactions == before + 1);
  assert(hashi_gba_eeprom_transfer_end(e, 3, CANCELLED));
  // a new request abandons an unread response; a response read short of 68 units is dropped
  Bits r = read_request(6, 9, 0);
  NEXT;
  assert(send(e, t, &r, COMPLETE));
  assert(send(e, t, &r, COMPLETE) && s->abandoned_transactions == before + 2);
  assert(hashi_gba_eeprom_transfer_begin(e, 3, FROM, 2, 30));
  for (int i = 0; i < 30; i++) { uint32_t v; assert(hashi_gba_eeprom_read(e, t, BASE, 2, &v) == 1); }
  const uint32_t shorts = s->short_transactions;
  assert(hashi_gba_eeprom_transfer_end(e, 3, COMPLETE) && s->short_transactions == shorts + 1);
  // rejected parameters
  assert(!hashi_gba_eeprom_transfer_begin(e, 2, TO, 2, 9) && !hashi_gba_eeprom_transfer_begin(e, 3, TO, 4, 9) && !hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 0));
  assert(!hashi_gba_eeprom_transfer_begin(e, 3, (HashiGbaEepromDir)7, 2, 9) && !hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 0x10001));
#undef NEXT
  hashi_gba_eeprom_destroy(e);
}

static void test_busy_and_strays(void) {
  HashiGbaEeprom* e = make(512);
  const HashiGbaEepromStats* s = hashi_gba_eeprom_stats(e);
  Bits w = write_request(6, 1, GAME_BLOCK, 0);
  assert(send(e, 100, &w, COMPLETE));
  Bits other = write_request(6, 2, 0x4444444444444444ull, 0);
  assert(send(e, 500, &other, COMPLETE)); // arrives while the chip is programming: lost
  assert(s->ignored_busy_writes == 73 && block_at(e, 2) == 0xffffffffffffffffull && s->writes_committed == 1);
  Bits r = read_request(6, 1, 0);
  assert(send(e, 600, &r, COMPLETE) && s->read_requests == 0 && s->ignored_busy_writes == 73 + 9);
  // a response unit read during programming returns 0 and is counted
  assert(hashi_gba_eeprom_transfer_begin(e, 3, FROM, 2, 1));
  uint32_t v = 7;
  assert(hashi_gba_eeprom_read(e, 700, BASE, 2, &v) == 1 && v == 0 && s->reads_while_busy == 1);
  assert(hashi_gba_eeprom_transfer_end(e, 3, COMPLETE));
  // once ready, the same request works
  assert(send(e, 100 + WCY, &r, COMPLETE) && recv(e, 100 + WCY) == GAME_BLOCK && s->read_requests == 1);
  // not our address / wrong widths / strays
  assert(hashi_gba_eeprom_write(e, 0, 0x0c000000, 2, 1) == 0 && hashi_gba_eeprom_read(e, 0, 0x0c000000, 2, &v) == 0);
  assert(hashi_gba_eeprom_read(e, 0, BASE, 1, &v) == -1 && hashi_gba_eeprom_read(e, 0, BASE, 4, &v) == -1);
  assert(hashi_gba_eeprom_write(e, 0, BASE, 1, 1) == -1 && hashi_gba_eeprom_write(e, 0, BASE, 4, 1) == -1 && hashi_gba_eeprom_read(e, 0, BASE + 1, 2, &v) == -1);
  assert(s->bad_width == 5);
  const uint32_t strays = s->stray_writes;
  assert(hashi_gba_eeprom_write(e, 0, BASE, 2, 1) == 1 && s->stray_writes == strays + 1); // CPU bit write outside a transfer is ignored
  // wrong-direction access inside a transfer is a hard error
  assert(hashi_gba_eeprom_transfer_begin(e, 3, FROM, 2, 4));
  assert(hashi_gba_eeprom_write(e, 0, BASE, 2, 1) == -1);
  assert(hashi_gba_eeprom_transfer_end(e, 3, CANCELLED));
  // more units than declared
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 1));
  assert(hashi_gba_eeprom_write(e, 0, BASE, 2, 1) == 1 && hashi_gba_eeprom_write(e, 0, BASE, 2, 1) == -1);
  assert(hashi_gba_eeprom_transfer_end(e, 3, CANCELLED));
  // reset clears busy but keeps data
  assert(send(e, 10 * WCY, &other, COMPLETE) && hashi_gba_eeprom_busy(e, 10 * WCY + 1));
  hashi_gba_eeprom_reset(e);
  assert(!hashi_gba_eeprom_busy(e, 10 * WCY + 1) && block_at(e, 2) == 0x4444444444444444ull);
  hashi_gba_eeprom_destroy(e);
}

static void test_auto_capacity(void) {
  HashiGbaEeprom* e = make(0);
  assert(hashi_gba_eeprom_capacity(e) == 0);
  Bits r17 = read_request(14, 3, 0);
  assert(send(e, 0, &r17, COMPLETE) && hashi_gba_eeprom_capacity(e) == 8192);
  hashi_gba_eeprom_destroy(e);
  e = make(0);
  Bits w73 = write_request(6, 3, GAME_BLOCK, 0);
  assert(send(e, 0, &w73, COMPLETE) && hashi_gba_eeprom_capacity(e) == 512 && block_at(e, 3) == GAME_BLOCK);
  hashi_gba_eeprom_destroy(e);
  e = make(0); // a length that matches no request shape cannot decide
  Bits odd = read_request(6, 3, 0);
  odd.n = 10;
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 10) && hashi_gba_eeprom_capacity(e) == 0 && hashi_gba_eeprom_stats(e)->protocol_errors == 1);
  push(e, 0, &odd, 0, 10);
  assert(hashi_gba_eeprom_transfer_end(e, 3, COMPLETE));
  hashi_gba_eeprom_destroy(e);
  // an image decides when it is exactly 512 bytes; an 8192-byte container does not
  e = make(0);
  uint8_t img[8192];
  memset(img, 0, sizeof img);
  assert(hashi_gba_eeprom_load_image(e, img, 8192, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_OK && hashi_gba_eeprom_capacity(e) == 0);
  assert(send(e, 0, &w73, COMPLETE) && hashi_gba_eeprom_capacity(e) == 512); // zero tail: 512 is consistent with the container
  hashi_gba_eeprom_destroy(e);
  e = make(0);
  img[4000] = 0x42; // data beyond 512 bytes: the chip cannot be a 512-byte part
  assert(hashi_gba_eeprom_load_image(e, img, 8192, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_OK);
  assert(hashi_gba_eeprom_transfer_begin(e, 3, TO, 2, 73) && hashi_gba_eeprom_capacity(e) == 0 && hashi_gba_eeprom_stats(e)->protocol_errors == 1);
  assert(hashi_gba_eeprom_transfer_end(e, 3, CANCELLED));
  hashi_gba_eeprom_destroy(e);
  e = make(0);
  assert(hashi_gba_eeprom_load_image(e, img, 512, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_OK && hashi_gba_eeprom_capacity(e) == 512);
  hashi_gba_eeprom_destroy(e);
}

static void test_images(void) {
  HashiGbaEeprom* e = make(512);
  uint8_t img[512], out[8192];
  for (unsigned i = 0; i < 512; i++) img[i] = (uint8_t)(i * 7 + 3);
  assert(hashi_gba_eeprom_load_image(e, img, 512, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_OK);
  assert(hashi_gba_eeprom_export_image(e, out, sizeof out, HASHI_GBA_EEPROM_TRANSFER_ORDER, 0) == 512 && !memcmp(out, img, 512));
  assert(hashi_gba_eeprom_export_image(e, out, sizeof out, HASHI_GBA_EEPROM_BLOCK_LE64, 0) == 512);
  for (unsigned b = 0; b < 64; b++) for (unsigned i = 0; i < 8; i++) assert(out[b * 8 + i] == img[b * 8 + 7 - i]);
  assert(hashi_gba_eeprom_export_image(e, out, sizeof out, HASHI_GBA_EEPROM_TRANSFER_ORDER, 8192) == 8192);
  for (unsigned i = 512; i < 8192; i++) assert(out[i] == 0);
  assert(hashi_gba_eeprom_export_image(e, out, 100, HASHI_GBA_EEPROM_TRANSFER_ORDER, 0) == 0 && !hashi_gba_eeprom_export_image(e, out, 8192, (HashiGbaEepromLayout)9, 0));
  // LE64 load/convert round trip
  HashiGbaEeprom* f = make(512);
  assert(hashi_gba_eeprom_load_image(f, img, 512, HASHI_GBA_EEPROM_BLOCK_LE64) == HASHI_GBA_EEPROM_OK);
  uint8_t back[512];
  assert(hashi_gba_eeprom_export_image(f, back, sizeof back, HASHI_GBA_EEPROM_BLOCK_LE64, 0) == 512 && !memcmp(back, img, 512));
  assert(hashi_gba_eeprom_export_image(f, back, sizeof back, HASHI_GBA_EEPROM_TRANSFER_ORDER, 0) == 512);
  for (unsigned b = 0; b < 64; b++) for (unsigned i = 0; i < 8; i++) assert(back[b * 8 + i] == img[b * 8 + 7 - i]);
  hashi_gba_eeprom_destroy(f);
  // containers: zero or 0xFF tail accepted, data in the tail rejected, short and mismatched sizes rejected
  uint8_t big[8192];
  memset(big, 0, sizeof big); memcpy(big, img, 512);
  assert(hashi_gba_eeprom_load_image(e, big, 8192, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_OK);
  memset(big + 512, 0xff, 8192 - 512);
  assert(hashi_gba_eeprom_load_image(e, big, 8192, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_OK);
  big[8000] = 1;
  assert(hashi_gba_eeprom_load_image(e, big, 8192, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_ERR_SIZE);
  assert(hashi_gba_eeprom_load_image(e, img, 511, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_ERR_SIZE);
  assert(hashi_gba_eeprom_load_image(e, img, 512, (HashiGbaEepromLayout)0) == HASHI_GBA_EEPROM_ERR_ARG && hashi_gba_eeprom_load_image(e, NULL, 512, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_ERR_ARG);
  assert(hashi_gba_eeprom_export_image(e, out, sizeof out, HASHI_GBA_EEPROM_TRANSFER_ORDER, 0) == 512 && !memcmp(out, img, 512)); // failed loads changed nothing
  hashi_gba_eeprom_destroy(e);
  e = make(8192);
  assert(hashi_gba_eeprom_load_image(e, img, 512, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_ERR_SIZE);
  hashi_gba_eeprom_destroy(e);
}

static void test_dirty(void) {
  HashiGbaEeprom* e = make(512);
  uint64_t g = 99;
  assert(!hashi_gba_eeprom_dirty(e, &g) && g == 0);
  uint8_t img[512];
  memset(img, 0x11, sizeof img);
  assert(hashi_gba_eeprom_load_image(e, img, 512, HASHI_GBA_EEPROM_TRANSFER_ORDER) == HASHI_GBA_EEPROM_OK);
  assert(hashi_gba_eeprom_dirty(e, &g)); hashi_gba_eeprom_mark_clean(e, g); assert(!hashi_gba_eeprom_dirty(e, NULL));
  Bits w = write_request(6, 4, GAME_BLOCK, 0);
  assert(send(e, 0, &w, COMPLETE));
  assert(hashi_gba_eeprom_dirty(e, &g));
  const uint64_t captured = g; // a flush starts here
  Bits w2 = write_request(6, 5, 0x5555555555555555ull, 0);
  assert(send(e, WCY, &w2, COMPLETE));
  hashi_gba_eeprom_mark_clean(e, captured);
  assert(hashi_gba_eeprom_dirty(e, &g) && g > captured); // the later write is still dirty
  hashi_gba_eeprom_mark_clean(e, g);
  assert(!hashi_gba_eeprom_dirty(e, NULL));
  hashi_gba_eeprom_mark_clean(e, g + 100); // a generation from the future is ignored
  assert(send(e, 3 * WCY, &w2, COMPLETE) && !hashi_gba_eeprom_dirty(e, NULL)); // rewriting identical data is not a change
  hashi_gba_eeprom_destroy(e);
}

static void fix_crc(uint8_t* b, size_t n) {
  uint32_t crc = 0xffffffffu;
  for (size_t i = 0; i + 4 < n; i++) { crc ^= b[i]; for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u))); }
  crc = ~crc;
  for (int i = 0; i < 4; i++) b[n - 4 + (size_t)i] = (uint8_t)(crc >> (i * 8));
}
static size_t snap(HashiGbaEeprom* e, uint64_t now, uint8_t* buf, size_t cap) { size_t n = hashi_gba_eeprom_save_state(e, now, buf, cap); assert(n); return n; }

static void test_state(void) {
  uint8_t sa[9000], sb[9000], ta[9000], tb[9000];
  // mid-request, suspended
  HashiGbaEeprom* a = make(512);
  Bits w = write_request(6, 12, GAME_BLOCK, 0);
  assert(hashi_gba_eeprom_transfer_begin(a, 3, TO, 2, 73));
  push(a, 50, &w, 0, 45);
  assert(hashi_gba_eeprom_transfer_end(a, 3, SUSPENDED));
  size_t n = snap(a, 60, sa, sizeof sa);
  assert(n == hashi_gba_eeprom_state_size(a) && n == 56 + 512 + 4);
  HashiGbaEeprom* b = make(512);
  assert(hashi_gba_eeprom_load_state(b, 60, sa, n) == HASHI_GBA_EEPROM_OK);
  assert(snap(b, 60, sb, sizeof sb) == n && !memcmp(sa, sb, n));
  for (HashiGbaEeprom* d = a;; d = b) {
    assert(hashi_gba_eeprom_transfer_resume(d, 3, TO, 2, 28));
    push(d, 70, &w, 45, 73);
    assert(hashi_gba_eeprom_transfer_end(d, 3, COMPLETE) && block_at(d, 12) == GAME_BLOCK);
    if (d == b) break;
  }
  assert(snap(a, 1000, ta, sizeof ta) == snap(b, 1000, tb, sizeof tb) && !memcmp(ta, tb, hashi_gba_eeprom_state_size(a)));
  hashi_gba_eeprom_destroy(a); hashi_gba_eeprom_destroy(b);

  // mid-response with a transfer in flight
  a = make(512); b = make(512);
  w = write_request(6, 3, 0xfedcba9876543210ull, 0);
  assert(send(a, 0, &w, COMPLETE));
  Bits r = read_request(6, 3, 0);
  assert(send(a, WCY, &r, COMPLETE));
  assert(hashi_gba_eeprom_transfer_begin(a, 3, FROM, 2, 68));
  uint64_t got = 0;
  for (int i = 0; i < 10; i++) { uint32_t v; assert(hashi_gba_eeprom_read(a, WCY, BASE, 2, &v) == 1); if (i >= 4) got = (got << 1) | v; }
  n = snap(a, WCY, sa, sizeof sa);
  assert(hashi_gba_eeprom_load_state(b, WCY, sa, n) == HASHI_GBA_EEPROM_OK);
  uint64_t got_b = got;
  for (int i = 10; i < 68; i++) {
    uint32_t va, vb;
    assert(hashi_gba_eeprom_read(a, WCY, BASE, 2, &va) == 1 && hashi_gba_eeprom_read(b, WCY, BASE, 2, &vb) == 1 && va == vb);
    got = (got << 1) | va; got_b = (got_b << 1) | vb;
  }
  assert(got == 0xfedcba9876543210ull && got_b == got);
  assert(hashi_gba_eeprom_transfer_end(a, 3, COMPLETE) && hashi_gba_eeprom_transfer_end(b, 3, COMPLETE));
  hashi_gba_eeprom_destroy(a); hashi_gba_eeprom_destroy(b);

  // busy time is saved as time remaining AT the save time, even if nothing touched the chip meanwhile, and re-based on load
  a = make(512); b = make(512);
  w = write_request(6, 1, GAME_BLOCK, 0);
  assert(send(a, 1000, &w, COMPLETE));
  n = snap(a, 51000, sa, sizeof sa); // 50000 cycles of idle time, no EEPROM access since the write
  assert(hashi_gba_eeprom_load_state(b, 7000000, sa, n) == HASHI_GBA_EEPROM_OK);
  const uint64_t remaining = WCY - 50000;
  assert(hashi_gba_eeprom_busy(b, 7000000 + remaining - 1) && !hashi_gba_eeprom_busy(b, 7000000 + remaining));
  assert(block_at(b, 1) == GAME_BLOCK);
  n = snap(a, 1000 + WCY + 5, sa, sizeof sa); // saved after the busy period ended
  assert(hashi_gba_eeprom_load_state(b, 9, sa, n) == HASHI_GBA_EEPROM_OK && !hashi_gba_eeprom_busy(b, 9));
  n = snap(a, 5, sa, sizeof sa); // a clock earlier than the write: remaining is capped by the write time, never negative
  assert(hashi_gba_eeprom_load_state(b, 5, sa, n) == HASHI_GBA_EEPROM_OK);
  hashi_gba_eeprom_destroy(a); hashi_gba_eeprom_destroy(b);

  // an unresolved capacity round-trips too, and an 8 KB device round-trips
  a = make(0); b = make(0);
  n = snap(a, 0, sa, sizeof sa);
  assert(n == 56 + 8192 + 4 && hashi_gba_eeprom_load_state(b, 0, sa, n) == HASHI_GBA_EEPROM_OK);
  hashi_gba_eeprom_destroy(a); hashi_gba_eeprom_destroy(b);
  a = make(8192); b = make(8192);
  w = write_request(14, 1000, GAME_BLOCK, 0);
  assert(send(a, 0, &w, COMPLETE));
  n = snap(a, 10, sa, sizeof sa);
  assert(hashi_gba_eeprom_load_state(b, 10, sa, n) == HASHI_GBA_EEPROM_OK && block_at(b, 1000) == GAME_BLOCK);
  hashi_gba_eeprom_destroy(a); hashi_gba_eeprom_destroy(b);
}

static void expect_reject(HashiGbaEeprom* d, uint64_t now, const uint8_t* bad, size_t len, HashiGbaEepromStatus want) {
  uint8_t before[9000], after[9000];
  const size_t nb = snap(d, now, before, sizeof before);
  assert(hashi_gba_eeprom_load_state(d, now, bad, len) == want);
  assert(snap(d, now, after, sizeof after) == nb && !memcmp(before, after, nb)); // a rejected load leaves the device untouched
}
static void test_state_rejection(void) {
  HashiGbaEeprom* a = make(512);
  Bits w = write_request(6, 12, GAME_BLOCK, 0);
  assert(hashi_gba_eeprom_transfer_begin(a, 3, TO, 2, 73));
  push(a, 50, &w, 0, 30);
  assert(hashi_gba_eeprom_transfer_end(a, 3, SUSPENDED));
  uint8_t good[9000], bad[9100];
  const size_t n = snap(a, 60, good, sizeof good);
  HashiGbaEeprom* d = make(512);
  Bits w2 = write_request(6, 40, 0x7777777777777777ull, 0);
  assert(send(d, 0, &w2, COMPLETE)); // give the target distinctive state so "untouched" means something
  expect_reject(d, 100, good, n - 1, HASHI_GBA_EEPROM_ERR_STATE);
  expect_reject(d, 100, good, 0, HASHI_GBA_EEPROM_ERR_STATE);
  memcpy(bad, good, n); bad[n] = 0;
  expect_reject(d, 100, bad, n + 1, HASHI_GBA_EEPROM_ERR_STATE);
  { memcpy(bad, good, n); bad[0] ^= 1; expect_reject(d, 100, bad, n, HASHI_GBA_EEPROM_ERR_STATE); }
  { memcpy(bad, good, n); bad[n - 1] ^= 1; expect_reject(d, 100, bad, n, HASHI_GBA_EEPROM_ERR_STATE); }
  { memcpy(bad, good, n); bad[100] ^= 1; expect_reject(d, 100, bad, n, HASHI_GBA_EEPROM_ERR_STATE); } // data corrupted, CRC stale
  static const struct { size_t offset; uint8_t value; } edits[] = {
    {4, 2},      // version
    {6, 1},      // flags
    {16, 9},     // phase out of range
    {17, 3},     // transfer state out of range
    {18, 1},     // wrong DMA channel
    {19, 7},     // bad direction
    {20, 4},     // bad width
    {21, 3},     // request type out of range
    {22, 1},     // type bits outside the TYPE phase
    {23, 1},     // reserved
    {26, 1},     // reserved
    {25, 2},     // bit index beyond the field
    {30, 2},     // units left > 0x10000
    {35, 1},     // address far beyond the chip
    {36, 1},     // stray block bytes outside a write phase would be fine here (WDATA); see below
    {51, 1},     // busy remaining beyond the write time
    {52, 5},     // data length mismatch
    {57, 0x12}   // (data byte; valid on its own, so this one is accepted below)
  };
  for (unsigned i = 0; i < sizeof edits / sizeof *edits; i++) {
    memcpy(bad, good, n);
    bad[edits[i].offset] = edits[i].value;
    fix_crc(bad, n);
    HashiGbaEeprom* t = make(512);
    const HashiGbaEepromStatus s = hashi_gba_eeprom_load_state(t, 100, bad, n);
    if (edits[i].offset == 36 || edits[i].offset == 57) assert(s == HASHI_GBA_EEPROM_OK); // block bytes in WDATA and data bytes are legitimate content
    else assert(s == HASHI_GBA_EEPROM_ERR_STATE);
    hashi_gba_eeprom_destroy(t);
  }
  // inconsistent phase/transfer combinations with a valid CRC
  { memcpy(bad, good, n); bad[17] = 0; bad[18] = 0; bad[19] = 0; bad[20] = 0; bad[28] = bad[29] = bad[30] = bad[31] = 0; fix_crc(bad, n); expect_reject(d, 100, bad, n, HASHI_GBA_EEPROM_ERR_STATE); } // mid-request with no transfer
  { memcpy(bad, good, n); bad[19] = 2; fix_crc(bad, n); expect_reject(d, 100, bad, n, HASHI_GBA_EEPROM_ERR_STATE); }                                                   // mid-request but FROM_CHIP
  // wrong device configuration
  { HashiGbaEeprom* big = make(8192); expect_reject(big, 100, good, n, HASHI_GBA_EEPROM_ERR_CAPACITY); hashi_gba_eeprom_destroy(big); }
  { HashiGbaEepromConfig cfg = {ROM16, 512, 5}; HashiGbaEeprom* odd = hashi_gba_eeprom_create(&cfg); assert(odd); expect_reject(odd, 100, good, n, HASHI_GBA_EEPROM_ERR_STATE); hashi_gba_eeprom_destroy(odd); }
  assert(hashi_gba_eeprom_load_state(d, 100, NULL, n) == HASHI_GBA_EEPROM_ERR_ARG && hashi_gba_eeprom_load_state(NULL, 100, good, n) == HASHI_GBA_EEPROM_ERR_ARG);
  // the good blob still loads, after all the failures, and replaces the distinctive state
  assert(hashi_gba_eeprom_load_state(d, 100, good, n) == HASHI_GBA_EEPROM_OK && block_at(d, 40) == 0xffffffffffffffffull);
  hashi_gba_eeprom_destroy(a); hashi_gba_eeprom_destroy(d);
}

// ---- files
static char dir[512];
static void make_dir(void) {
#ifndef _WIN32
  const char* t = getenv("TMPDIR");
  snprintf(dir, sizeof dir, "%s/hashi_eeprom_XXXXXX", t && *t ? t : "/tmp");
  assert(mkdtemp(dir));
#else
  snprintf(dir, sizeof dir, ".");
#endif
}
static void path(char* out, size_t cap, const char* name) { snprintf(out, cap, "%s/eeprom_contract_%s", dir, name); }
static void write_bytes(const char* p, const uint8_t* b, size_t n) { FILE* f = fopen(p, "wb"); assert(f && fwrite(b, 1, n, f) == n); fclose(f); }
static size_t read_bytes(const char* p, uint8_t* b, size_t cap) { FILE* f = fopen(p, "rb"); if (!f) return (size_t)-1; size_t n = fread(b, 1, cap, f); fclose(f); return n; }
static int file_exists(const char* p) { FILE* f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }
static int recognize_game(void* user, const uint8_t* image, size_t length) { (void)user; return length >= 8 && !memcmp(image, "\x68\x61\x73\x68\x69\x74\x73\x74", 8); }
static int recognize_any(void* user, const uint8_t* image, size_t length) { (void)user; (void)image; (void)length; return 1; }
static int failing_replace(const char* a, const char* b) { (void)a; (void)b; return 0; }

static void test_files(void) {
  make_dir();
  char src[600], work[600], work2[600], tmp[620];
  path(src, sizeof src, "source.sav"); path(work, sizeof work, "working.sav"); path(work2, sizeof work2, "working2.sav");
  snprintf(tmp, sizeof tmp, "%s.tmp", work);
  uint8_t legacy[8192], orig[8192], now_bytes[8192];
  memset(legacy, 0, sizeof legacy);
  memcpy(legacy, "tstihsah", 8);          // block 0 as the existing (BLOCK_LE64) saves hold it
  memcpy(legacy + 8, "\x01\x02\x03\x04\x05\x06\x07\x08", 8);
  memcpy(orig, legacy, sizeof legacy);
  write_bytes(src, legacy, sizeof legacy);

  // layout recognition never guesses: it reports one layout, none, or an ambiguity
  HashiGbaEepromLayout layout = (HashiGbaEepromLayout)0;
  assert(hashi_gba_eeprom_probe_layout(legacy, sizeof legacy, recognize_game, NULL, &layout) == HASHI_GBA_EEPROM_OK && layout == HASHI_GBA_EEPROM_BLOCK_LE64);
  uint8_t hw[8192]; memcpy(hw, legacy, sizeof hw);
  for (unsigned b = 0; b < 1024; b++) for (unsigned i = 0; i < 4; i++) { uint8_t t = hw[b * 8 + i]; hw[b * 8 + i] = hw[b * 8 + 7 - i]; hw[b * 8 + 7 - i] = t; }
  assert(hashi_gba_eeprom_probe_layout(hw, sizeof hw, recognize_game, NULL, &layout) == HASHI_GBA_EEPROM_OK && layout == HASHI_GBA_EEPROM_TRANSFER_ORDER);
  uint8_t junk[64]; memset(junk, 0x5a, sizeof junk);
  assert(hashi_gba_eeprom_probe_layout(junk, sizeof junk, recognize_game, NULL, &layout) == HASHI_GBA_EEPROM_ERR_LAYOUT);
  assert(hashi_gba_eeprom_probe_layout(junk, sizeof junk, recognize_any, NULL, &layout) == HASHI_GBA_EEPROM_ERR_AMBIGUOUS);
  assert(hashi_gba_eeprom_probe_layout(NULL, 8, recognize_game, NULL, &layout) == HASHI_GBA_EEPROM_ERR_ARG);

  // import: the legacy source is read once, converted into a NEW working file, and never touched
  HashiGbaEeprom* e = make(512);
  HashiGbaEepromFiles f = {src, HASHI_GBA_EEPROM_BLOCK_LE64, work, HASHI_GBA_EEPROM_TRANSFER_ORDER, 8192, recognize_game, NULL, NULL};
  assert(hashi_gba_eeprom_attach_files(e, &f) == HASHI_GBA_EEPROM_OK);
  assert(read_bytes(work, now_bytes, sizeof now_bytes) == 8192 && !memcmp(now_bytes, "\x68\x61\x73\x68\x69\x74\x73\x74", 8) && block_at(e, 0) == GAME_BLOCK);
  assert(read_bytes(src, now_bytes, sizeof now_bytes) == 8192 && !memcmp(now_bytes, orig, 8192)); // source byte-identical
  assert(!hashi_gba_eeprom_dirty(e, NULL));
  // protocol write -> flush touches only the working copy
  Bits w = write_request(6, 20, 0x1020304050607080ull, 0);
  assert(send(e, 0, &w, COMPLETE) && hashi_gba_eeprom_dirty(e, NULL));
  assert(hashi_gba_eeprom_flush(e) == HASHI_GBA_EEPROM_OK && !hashi_gba_eeprom_dirty(e, NULL));
  assert(read_bytes(work, now_bytes, sizeof now_bytes) == 8192 && !memcmp(now_bytes + 160, "\x10\x20\x30\x40\x50\x60\x70\x80", 8));
  assert(read_bytes(src, now_bytes, sizeof now_bytes) == 8192 && !memcmp(now_bytes, orig, 8192));
  assert(!file_exists(tmp));
  // a failed replace leaves the chip dirty and no temp file behind; a later good flush succeeds
  Bits w2 = write_request(6, 21, 0x0a0b0c0d0e0f1011ull, 0);
  assert(send(e, WCY, &w2, COMPLETE));
  hashi_gba_eeprom_destroy(e);
  e = make(512);
  f.replace = failing_replace;
  assert(hashi_gba_eeprom_attach_files(e, &f) == HASHI_GBA_EEPROM_OK); // resumes from the working file
  assert(block_at(e, 20) == 0x1020304050607080ull && block_at(e, 21) == 0);
  assert(send(e, 0, &w2, COMPLETE) && hashi_gba_eeprom_flush(e) == HASHI_GBA_EEPROM_ERR_IO && hashi_gba_eeprom_dirty(e, NULL) && !file_exists(tmp));
  assert(read_bytes(work, now_bytes, sizeof now_bytes) == 8192 && now_bytes[168] == 0 && now_bytes[175] == 0); // working file untouched by the failed flush
  hashi_gba_eeprom_destroy(e);
  e = make(512);
  f.replace = NULL;
  assert(hashi_gba_eeprom_attach_files(e, &f) == HASHI_GBA_EEPROM_OK && block_at(e, 21) == 0); // the failed flush left the working file as it was
  assert(send(e, 0, &w2, COMPLETE) && hashi_gba_eeprom_flush(e) == HASHI_GBA_EEPROM_OK && !hashi_gba_eeprom_dirty(e, NULL));
  hashi_gba_eeprom_destroy(e);
  e = make(512);
  assert(hashi_gba_eeprom_attach_files(e, &f) == HASHI_GBA_EEPROM_OK && block_at(e, 21) == 0x0a0b0c0d0e0f1011ull && block_at(e, 20) == 0x1020304050607080ull);
  hashi_gba_eeprom_destroy(e);

  // wrong declared layout is refused by the game's recognizer and creates nothing
  remove(work);
  e = make(512);
  HashiGbaEepromFiles wrong = f;
  wrong.source_layout = HASHI_GBA_EEPROM_TRANSFER_ORDER;
  assert(hashi_gba_eeprom_attach_files(e, &wrong) == HASHI_GBA_EEPROM_ERR_LAYOUT && !file_exists(work));
  assert(hashi_gba_eeprom_flush(e) == HASHI_GBA_EEPROM_ERR_ARG); // nothing attached
  hashi_gba_eeprom_destroy(e);
  // working path == source path is protected, by name
  e = make(512);
  HashiGbaEepromFiles same = f;
  same.working_path = src;
  assert(hashi_gba_eeprom_attach_files(e, &same) == HASHI_GBA_EEPROM_ERR_PROTECTED);
  assert(read_bytes(src, now_bytes, sizeof now_bytes) == 8192 && !memcmp(now_bytes, orig, 8192));
  hashi_gba_eeprom_destroy(e);
  // no source: blank chip, the first flush creates the working file; bad arguments are rejected
  e = make(512);
  HashiGbaEepromFiles blank = {NULL, HASHI_GBA_EEPROM_TRANSFER_ORDER, work2, HASHI_GBA_EEPROM_TRANSFER_ORDER, 0, NULL, NULL, NULL};
  assert(hashi_gba_eeprom_attach_files(e, &blank) == HASHI_GBA_EEPROM_OK && !file_exists(work2));
  assert(hashi_gba_eeprom_flush(e) == HASHI_GBA_EEPROM_OK && file_exists(work2) && read_bytes(work2, now_bytes, sizeof now_bytes) == 512);
  HashiGbaEepromFiles none = {NULL, HASHI_GBA_EEPROM_TRANSFER_ORDER, NULL, HASHI_GBA_EEPROM_TRANSFER_ORDER, 0, NULL, NULL, NULL};
  assert(hashi_gba_eeprom_attach_files(e, &none) == HASHI_GBA_EEPROM_ERR_ARG && hashi_gba_eeprom_attach_files(e, NULL) == HASHI_GBA_EEPROM_ERR_ARG);
  HashiGbaEepromFiles badlayout = blank;
  badlayout.working_layout = (HashiGbaEepromLayout)0;
  assert(hashi_gba_eeprom_attach_files(e, &badlayout) == HASHI_GBA_EEPROM_ERR_ARG);
  HashiGbaEepromFiles missing = f;
  missing.source_path = "/nonexistent/hashi-eeprom-source.sav"; remove(work);
  assert(hashi_gba_eeprom_attach_files(e, &missing) == HASHI_GBA_EEPROM_ERR_IO);
  hashi_gba_eeprom_destroy(e);
  remove(work); remove(work2); remove(src);
#ifndef _WIN32
  rmdir(dir);
#endif
}

// Optional: run the real (working-copy) game save through recognition. Never modifies the file.
static void test_real_save(void) {
  const char* p = getenv("HASHI_EEPROM_TEST_SAVE");
  if (!p || !*p) { puts("note: HASHI_EEPROM_TEST_SAVE not set; skipping the real-save recognition check"); return; }
  static uint8_t img[8192 + 1];
  const size_t n = read_bytes(p, img, sizeof img);
  assert(n == 8192);
  HashiGbaEepromLayout layout = (HashiGbaEepromLayout)0;
  assert(hashi_gba_eeprom_probe_layout(img, n, recognize_game, NULL, &layout) == HASHI_GBA_EEPROM_OK && layout == HASHI_GBA_EEPROM_BLOCK_LE64);
  HashiGbaEeprom* e = make(512);
  assert(hashi_gba_eeprom_load_image(e, img, n, layout) == HASHI_GBA_EEPROM_OK && block_at(e, 0) == GAME_BLOCK);
  // the game reads 32 blocks at boot: every one must be served exactly as stored
  for (unsigned b = 0; b < 32; b++) {
    Bits r = read_request(6, b, 0);
    assert(send(e, 0, &r, COMPLETE));
    assert(recv(e, 0) == block_at(e, b));
  }
  hashi_gba_eeprom_destroy(e);
  puts("real-save recognition: BLOCK_LE64, 32 boot blocks served");
}

int main(void) {
  test_selects_and_create();
  test_512_and_busy();
  test_8k();
  test_stop_bit_and_headers();
  test_partial_transfers();
  test_busy_and_strays();
  test_auto_capacity();
  test_images();
  test_dirty();
  test_state();
  test_state_rejection();
  test_files();
  test_real_save();
  puts("PASS native GBA EEPROM: decode, 512 B and 8 KB protocol, busy/ready on the injected clock, transfer suspend/resume/cancel, layouts, state, files");
  return 0;
}
