#pragma once

#include <Packet.h>
#include <string.h>

namespace mesh {

// Only fingerprints of signature-checked repeater adverts enter this ring.
// It supplements the forwarding cache, never clears it or grants trust.
class AdvertObservations {
  struct Entry {
    uint8_t hash[MAX_HASH_SIZE];
    uint32_t first;
    uint8_t paths, relayDelay;
  } entries[16]{};
  uint8_t next = 0;
  enum : uint8_t { kDirect = 1, kRelay = 2, kShared = 4 };

  static uint8_t origin(const Packet& p) {
    if (p.hasTransportCodes() && !p.transport_codes[0] && !p.transport_codes[1]) return kShared;
    return p.getPathHashCount() ? kRelay : kDirect;
  }

  Entry* find(const uint8_t* hash, uint32_t now) {
    for (auto& e : entries) {
      // Local RTC seconds only. Allow for the dispatcher's delayed RX queue.
      if (e.paths && now - e.first < 60 && !memcmp(e.hash, hash, MAX_HASH_SIZE)) return &e;
    }
    return nullptr;
  }

 public:
  bool wantDuplicate(const Packet& p, uint32_t now) {
    const uint8_t path = origin(p);
    if (path == kShared) return false;
    uint8_t hash[MAX_HASH_SIZE];
    p.calculatePacketHash(hash);
    Entry* e = find(hash, now);
    return e && !(e->paths & path);
  }

  // Called only after signature and repeater type checks. Return the local
  // relay reception time, if any, for a subsequently heard direct copy.
  uint32_t record(const Packet& p, uint32_t now) {
    uint8_t hash[MAX_HASH_SIZE];
    p.calculatePacketHash(hash);
    Entry* e = find(hash, now);
    if (!e) {
      e = &entries[next];
      next = (next + 1) % (sizeof(entries) / sizeof(entries[0]));
      memcpy(e->hash, hash, sizeof(e->hash));
      e->first = now;
      e->paths = 0;
    }
    const uint8_t path = origin(p);
    if (path == kRelay) e->relayDelay = (uint8_t)(now - e->first);
    e->paths |= path;
    return (e->paths & kRelay) ? e->first + e->relayDelay : 0;
  }
};

} // namespace mesh
