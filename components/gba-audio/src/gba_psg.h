// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#pragma once
#include <cstdint>
#define HASHI_GBA_AUDIO_PSG_FIELDS(X) X(frequency) X(length) X(active) X(dac) X(length_on) X(volume) X(envelope_period) X(envelope_clock) X(envelope_up) X(phase) X(duty) X(sweep_shadow) X(sweep_period) X(sweep_clock) X(sweep_shift) X(sweep_down) X(sweep_enabled) X(sweep_used) X(noise_width) X(noise_period)
struct NaGbaPsgChannel {
  uint64_t next=UINT64_MAX;
#define NA_FIELD(n) uint32_t n=0;
  HASHI_GBA_AUDIO_PSG_FIELDS(NA_FIELD)
#undef NA_FIELD
};
struct HashiGbaPsg {
  uint64_t now=0,next_sequence=32768;
  uint8_t sequence=0,wave[32]{};
  uint16_t registers[17]{};
  NaGbaPsgChannel channel[4];
  void reset(uint64_t cycle);
  bool write(unsigned offset,uint16_t value,bool master,uint16_t mask=0xffff);
  bool read(unsigned offset,uint16_t& value)const;
  void advance(uint64_t until);
  int mix(bool left,unsigned ratio)const;
  unsigned active_mask()const;
  bool valid()const;
private:
  void trigger(unsigned index);
  void sequence_tick();
  unsigned period(unsigned index)const;
};
