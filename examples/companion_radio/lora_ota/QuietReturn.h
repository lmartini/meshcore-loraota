// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace companion_ota {
// A single completed operation owns the timer. Unsigned subtraction also
// handles millis() wrapping while a receiver is still advertising.
class QuietReturn {
  bool armed=false;
  uint32_t since=0;
public:
  void finish(bool success,uint32_t now) { armed=success; since=now; }
  void cancel() { armed=false; }
  bool active() const { return armed; }
  void heard(uint32_t now) { if (armed) since=now; }
  bool due(uint32_t now) const { return armed && uint32_t(now-since)>=30000u; }
};
}
