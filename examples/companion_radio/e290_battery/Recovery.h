#pragma once
#include <stdint.h>

namespace e290_battery {
// Stored in RTC RAM, never written to flash at the low-voltage cutoff.
struct Recovery {
  uint32_t magic;
  uint32_t inverse;
  uint32_t held_seconds;
  uint32_t stable;
  bool active() const {
    return magic == 0xE290BA71UL && inverse == ~uint32_t(0xE290BA71UL) &&
           held_seconds <= 7200 && stable <= 1;
  }
  void clear() { magic = inverse = held_seconds = stable = 0; }
  void start() { magic = 0xE290BA71UL; inverse = ~magic; held_seconds = stable = 0; }
  bool sample(uint16_t mv, uint16_t recover_mv, uint32_t delay_seconds, bool timer_wake, uint16_t max_mv = 5000) {
    if (!timer_wake) { held_seconds = 0; stable = 0; }
    if (mv < recover_mv || mv > max_mv) { held_seconds = stable = 0; return false; }
    if (stable && timer_wake && held_seconds < 7200) held_seconds += 30;
    stable = 1;
    return held_seconds >= delay_seconds;
  }
};
}
