#pragma once
#include <stdint.h>

namespace hsm {
using Time = uint64_t; // Monotonic microseconds.
constexpr Time Second = 1000000;
constexpr unsigned MaxHops = 10, Chunk = 200;
// Fixed topology for the original analytical model and its reference vectors.
constexpr unsigned Links = 5, Nodes = Links + 1;

struct Profile {
  uint8_t sf;
  uint32_t bandwidthHz, bitRate, deviationHz;
};
constexpr Profile Profiles[] = {
  {7,250000,0,0}, {6,250000,0,0}, {5,250000,0,0}, {5,500000,0,0},
  {0,467000,300000,75000}
};

// Decisions only. Neither a requested change nor a timer can retune the radio.
class Speed {
  bool fast = true;
  uint8_t highest = 3;
  void request(uint8_t n) {
    target = n;
    pending = true;
    clean = retries = probes = 0;
  }
public:
  uint8_t level = 0, target = 0, ceiling = 3;
  uint8_t clean = 0, retries = 0, probes = 0;
  bool pending = false, recovering = false;
  Time resumeAt = 0;

  // Bit i denotes qualified or mutually permitted profile i.
  bool configure(unsigned qualified, unsigned allowed) {
    if (!(qualified & allowed & 1)) return false;
    *this = Speed();
    highest = ceiling = 0;
    while (highest < 4 && (allowed & (2u << highest))) ++highest;
    while (ceiling < 3 && ceiling < highest && (qualified & (2u << ceiling))) ++ceiling;
    return true;
  }
  void progress(bool contiguous, bool complete = false) {
    if (pending || complete) return;
    if (fast && contiguous) {
      fast = false;
      if (level < ceiling) { request(ceiling); return; }
    }
    if (level < highest && clean >= (level == 3 ? 50 : 20)) request(level + 1);
  }
  void retire(bool firstTry, uint8_t sentLevel) {
    if (pending || sentLevel != level) return;
    if (!firstTry) clean = 0;
    else if (clean < 50) ++clean;
  }
  void recover(Time now, bool uncertain = false) {
    uint8_t failed = uncertain ? target : level;
    ceiling = failed ? failed - 1 : 0;
    fast = recovering = true;
    resumeAt = now + 12 * Second;
    request(0);
  }
  void expired(Time now, unsigned attempts) {
    if (recovering) return;
    if (attempts >= 10) { recover(now); return; }
    if (pending) return;
    clean = 0;
    if (retries < 255) ++retries;
    if (level && retries >= 5) {
      ceiling = level - 1;
      request(ceiling);
    }
  }
  void trial(Time now, bool authenticatedRoundTrip) {
    if (!pending || target != 4 || probes >= 3) return;
    if (!authenticatedRoundTrip) recover(now, true);
    else ++probes;
  }
  bool eligible(Time boundary) const {
    return pending && (!recovering || boundary >= resumeAt) && (target != 4 || probes == 3);
  }
  bool activate(Time boundary, uint8_t committedLevel) {
    if (!eligible(boundary) || committedLevel != target) return false;
    level = target;
    pending = recovering = false;
    return true;
  }
};
} // namespace hsm
