#pragma once

#include <Packet.h>
#include <stdio.h>
#include <string.h>

namespace mesh {

// Only called for otherwise forwardable packets, after duplicate suppression.
// MeshCore v1 exposes one common source byte across addressed packet types.
class FloodLimiter {
  static constexpr uint32_t WINDOW = 10000;
  static constexpr unsigned CAPACITY = 128;
  static_assert((CAPACITY & (CAPACITY-1)) == 0, "power of two required");

  // Precise timestamps for the first 128 active admissions. If the FIFO
  // fills, charge only the new admission to a coarse 10s bucket for its
  // own source. Never evict a different sender or impose a network cap.
  uint8_t count[256]{};
  uint8_t spill[2][256]{};
  uint32_t bucketStart = 0;
  uint8_t current = 0;
  bool spilling = false;
  uint16_t time[CAPACITY]{};
  uint8_t source[CAPACITY]{};
  uint8_t head = 0, used = 0;
  uint32_t lastCheck = 0;
  uint32_t passed = 0, dropped = 0, unknown = 0, overflow = 0;

  void clearHistory() {
    used = head = 0;
    memset(count, 0, sizeof(count));
    if (spilling) memset(spill, 0, sizeof(spill));
    spilling = false;
  }

  void expire(uint32_t now) {
    // Previous live timestamps are <10s old at lastCheck. After an idle
    // gap clear the whole window, so uint16_t differences are unambiguous.
    if (now - lastCheck >= WINDOW) {
      clearHistory();
    } else {
      while (used && uint16_t(now - time[head]) >= WINDOW) {
        --count[source[head]];
        head = (head + 1) & (CAPACITY - 1);
        --used;
      }
    }
    // Keep both the current and preceding overflow buckets. Each excess
    // admission expires after 10-20s, even under continuous saturation.
    if (spilling && now - bucketStart >= WINDOW) {
      current ^= 1;
      memset(spill[current], 0, sizeof(spill[current]));
      bucketStart += WINDOW;
    }
    lastCheck = now;
  }

  static bool getSource(const Packet& p, uint8_t& src) {
    if (p.getPayloadVer() != PAYLOAD_VER_1) return false;
    switch (p.getPayloadType()) {
      case PAYLOAD_TYPE_REQ:
      case PAYLOAD_TYPE_RESPONSE:
      case PAYLOAD_TYPE_TXT_MSG:
      case PAYLOAD_TYPE_PATH:
        if (p.payload_len <= 2 + CIPHER_MAC_SIZE) return false;
        src = p.payload[1];
        return true;
      case PAYLOAD_TYPE_ANON_REQ:
        if (p.payload_len <= 1 + PUB_KEY_SIZE + CIPHER_MAC_SIZE) return false;
        src = p.payload[1];  // first byte of sender public key
        return true;
      case PAYLOAD_TYPE_ADVERT:
        if (p.payload_len < PUB_KEY_SIZE + 4 + SIGNATURE_SIZE) return false;
        src = p.payload[0];
        return true;
      default:
        return false;  // channel and ACK hashes do not identify senders
    }
  }

 public:
  bool allow(const Packet& p, uint32_t now, uint8_t limit) {
    if (!limit || !p.isRouteFlood()) return true;
    uint8_t src;
    if (!getSource(p, src)) {
      ++unknown;
      return true;
    }
    expire(now);
    if (count[src] + spill[0][src] + spill[1][src] >= limit) {
      ++dropped;
      return false;
    }
    if (used < CAPACITY) {
      unsigned tail = (head + used) & (CAPACITY - 1);
      time[tail] = uint16_t(now);
      source[tail] = src;
      ++used;
      ++count[src];
    } else {
      if (!spilling) {
        spilling = true;
        bucketStart = now;
      }
      ++spill[current][src];
      ++overflow;
    }
    ++passed;
    return true;
  }

  // Pass the arguments after "autoroute " or "ar ". Only repeaters
  // instantiate the limiter. Counters are cumulative since boot.
  template<class Save>
  bool command(const char* args, char* out, bool admin, uint8_t& limit, Save save) {
    if (!args || strncmp(args, "flood", 5) || (args[5] && args[5] != ' ')) return false;
    if (!admin) { strcpy(out, "ERR admin only"); return true; }
    args += 5;
    while (*args == ' ') ++args;
    if (!*args) {
      snprintf(out, 128, "autoroute flood %u/10s pass=%lu drop=%lu unknown=%lu overflow=%lu",
          unsigned(limit), (unsigned long)passed, (unsigned long)dropped,
          (unsigned long)unknown, (unsigned long)overflow);
      return true;
    }
    unsigned n = 0;
    const char* start = args;
    while (*args >= '0' && *args <= '9' && n <= 255) n = n*10 + (*args++ - '0');
    bool valid = args != start && n <= 255;
    while (*args == ' ') ++args;
    if (!valid || *args) { strcpy(out, "ERR autoroute flood [0-255]"); return true; }
    if (n != limit) {
      uint8_t old = limit;
      limit = uint8_t(n);
      if (!save()) {
        limit = old;
        strcpy(out, "ERR saving flood limit");
        return true;
      }
      clearHistory();
    }
    if (limit) snprintf(out, 128, "OK autoroute flood %u/10s", unsigned(limit));
    else strcpy(out, "OK autoroute flood off");
    return true;
  }
};
}
