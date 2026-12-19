// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define HASHI_GBA_EVENT_CAPACITY 64
// Shared native-host events: deterministic guest-clock deadlines, never wall time.
// IDs and priorities belong to host devices; no game/core code is stored here.
typedef struct HashiGbaEvent { uint64_t deadline; uint32_t value; uint16_t id, priority; } HashiGbaEvent;
typedef struct HashiGbaClock {
  uint64_t now;
  HashiGbaEvent events[HASHI_GBA_EVENT_CAPACITY];
  uint16_t heap[HASHI_GBA_EVENT_CAPACITY], position[HASHI_GBA_EVENT_CAPACITY], count;
} HashiGbaClock;
void hashi_gba_clock_init(HashiGbaClock*, uint64_t now);
int hashi_gba_clock_schedule(HashiGbaClock*, unsigned id, uint64_t deadline, unsigned priority, uint32_t value);
void hashi_gba_clock_cancel(HashiGbaClock*, unsigned id);
uint64_t hashi_gba_clock_next(const HashiGbaClock*);
// Pops one due event. Caller handles it and may reschedule. Equal-clock ordering
// is priority then ID, independent of insertion order or platform thread timing.
int hashi_gba_clock_pop(HashiGbaClock*, uint64_t until, HashiGbaEvent*);
// Refuses to advance across an unhandled deadline or backwards.
int hashi_gba_clock_advance(HashiGbaClock*, uint64_t until);
#ifdef __cplusplus
}
#endif
