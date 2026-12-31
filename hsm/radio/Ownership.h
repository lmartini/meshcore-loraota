#pragma once
#include <stdint.h>

namespace hsm {
// Single loop owner. The scheduler specifies the start of the handoff window
// and its exclusive deadline in the same millis() domain as Dispatcher.
class Ownership {
  uint32_t beginMs=0,endMs=0;
  bool session=false,armed=false,exclusive=false;
public:
  bool reserved() const { return session; }
  bool pending() const { return armed || exclusive; }
  bool held() const { return exclusive; }
  bool reserve() {
    if (session || exclusive) return false;
    session=true;
    return true;
  }
  bool arm(uint32_t now,uint32_t begin,uint32_t end) {
    if (!session || pending() || int32_t(begin-now)<0 ||
        int32_t(end-now)<=0 || int32_t(end-begin)<=0) return false;
    beginMs=begin; endMs=end; armed=true;
    return true;
  }
  bool admit(uint32_t now,uint32_t airtime) const {
    if (exclusive) return false;
    if (!armed) return true;
    // Match the dispatcher's 1.5x timeout, plus a small handoff margin.
    int32_t remaining=int32_t(beginMs-now);
    return remaining>0 && uint64_t(airtime)*3/2+5<uint32_t(remaining);
  }
  // The local LoRaOTA sender keeps exclusive use until DONE or cancellation.
  bool claimReserved() {
    if (!session || pending()) return false;
    return exclusive=true;
  }
  bool claim(uint32_t now,bool txActive,bool queued,bool receiving) {
    if (exclusive || txActive || receiving) return false;
    if (session) {
      if (!armed || int32_t(now-beginMs)<0 || int32_t(now-endMs)>=0) return false;
    } else if (queued) return false; // surveys never displace queued work
    armed=false;
    return exclusive=true;
  }
  void skipExpired(uint32_t now) {
    if (armed && int32_t(now-endMs)>=0) armed=false;
  }
  void restored() { exclusive=false; }
  void cancel() { session=armed=false; } // restoration is still mandatory
};
} // namespace hsm
