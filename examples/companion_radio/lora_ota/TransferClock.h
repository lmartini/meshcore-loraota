// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
namespace companion_ota {
// Monotonic millisecond timestamps supplied by esp_timer_get_time(), not redraws.
class TransferClock {
  uint64_t started_ = 0, elapsed_ = 0;
  bool running_ = false;
public:
  void start(uint64_t now) { started_ = now; elapsed_ = 0; running_ = true; }
  void stop(uint64_t now) {
    if(running_) { elapsed_ = now - started_; running_ = false; }
  }
  uint64_t elapsed(uint64_t now) const { return running_ ? now - started_ : elapsed_; }
};
}
