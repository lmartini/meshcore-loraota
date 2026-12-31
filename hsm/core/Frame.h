#pragma once
#include "Speed.h"
#include <string.h>

namespace hsm {
// Simulation assignments only. No MeshCore control subtype is allocated here.
enum Kind : uint8_t { Data=1, Ack, Poll, Sync, Start, Complete, Abort, Release };
struct Report {
  uint32_t base = 0, map = 0;
  uint16_t window = 32;
  uint32_t rate = 0;
  uint8_t peak = 0, limit = 0;
  uint32_t serial = 0;
  uint16_t flags = 0;
};
struct Receipt {
  uint32_t base = 0;
  uint8_t map = 0;
  uint32_t grant = 0;
  uint8_t queue = 0, status = 0;
};
struct Reference {
  uint32_t cycle = 0;
  uint8_t phase = 0, hold = 0;
  uint16_t error = 0;
  Time end = 0;
  uint32_t id = 0, age = 0;
};
struct Block {
  uint32_t index = 0;
  uint8_t size = 0, bytes[Chunk]{};
};
struct Frame {
  Kind kind = Poll;
  uint32_t session = 0;
  uint8_t link = 0, revision = 0;
  uint32_t seq = 0;
  bool appended = false;
  Block block; // Control bodies other than SYNC are opaque, without the index.
  Receipt ack;
  Report report;
  Reference sync;
};
struct Packet { uint8_t bytes[240]{}; unsigned size = 0; };

inline void put(uint8_t* p, uint64_t value, unsigned n) {
  while (n) { p[--n] = uint8_t(value); value >>= 8; }
}
inline uint64_t get(const uint8_t* p, unsigned n) {
  uint64_t value = 0;
  while (n--) value = (value << 8) | *p++;
  return value;
}

// One context per directional key. Backend authenticates the 20-byte header
// and seals/opens the body in place. Tag follows the body. Never use a null codec.
struct Protection {
  virtual bool crypt(bool seal, uint8_t* header, unsigned bodySize) = 0;
protected:
  ~Protection() = default;
};

struct Channel {
  // Adapter reserves [next,limit) durably before TX. Restore received from
  // durable state or use fresh keys after reboot. One ordered RF stream per peer.
  uint64_t next = 0, limit = 0, received = 0;
  bool encode(const Frame& f, Packet& packet, Protection& key) {
    packet.size = 0;
    if (!next || next >= limit || !f.session || !f.link || f.link > MaxHops ||
        !f.revision || (f.appended && f.kind != Ack)) return false;
    uint8_t* h = packet.bytes;
    uint8_t* b = h + 20;
    h[0] = 0x20 | f.kind; h[1] = f.appended;
    put(h+2,f.session,4); h[6] = f.link; h[7] = f.revision;
    put(h+8,next++,8); put(h+16,f.seq,4);
    unsigned n = 0;
    const Receipt& a = f.ack;
    const Report& r = f.report;
    const Reference& s = f.sync;
    switch (f.kind) {
      case Data:
        if (!f.block.size || f.block.size > Chunk) return false;
        put(b,f.block.index,4);
        memcpy(b+4,f.block.bytes,f.block.size);
        n = 4 + f.block.size;
        break;
      case Ack:
        put(b,a.base,4); b[4]=a.map; put(b+5,a.grant,4);
        b[9]=a.queue; b[10]=a.status; b[11]=0;
        n = 12;
        if (f.appended) {
          put(b+12,r.base,4); put(b+16,r.map,4); put(b+20,r.window,2);
          put(b+22,r.rate,4); b[26]=r.peak; b[27]=r.limit;
          put(b+28,r.serial,4); put(b+32,r.flags,2); put(b+34,0,2);
          n = 36;
        }
        break;
      case Sync:
        put(b,s.cycle,4); b[4]=s.phase; b[5]=s.hold; put(b+6,s.error,2);
        put(b+8,s.end,8); put(b+16,s.id,4); put(b+20,s.age,4);
        n = 24;
        break;
      case Poll: break;
      case Start: case Complete: case Abort: case Release:
        n = f.block.size;
        if (n > Chunk) return false;
        memcpy(b,f.block.bytes,n);
        break;
      default: return false;
    }
    if (!key.crypt(true,h,n)) return false;
    packet.size = n + 36;
    return true;
  }

  bool decode(Packet packet, Frame& out, Protection& key, uint32_t session,
              uint8_t link, uint8_t revision) {
    if (packet.size < 36 || packet.size > 240) return false;
    uint8_t* h = packet.bytes;
    const unsigned n = packet.size - 36;
    const uint64_t count = get(h+8,8);
    if ((h[0] >> 5) != 1 || h[1] > 1 || !session || !link || link > MaxHops ||
        !revision || get(h+2,4) != session || h[6] != link || h[7] != revision ||
        count <= received || !key.crypt(false,h,n)) return false;
    Frame f;
    f.kind = Kind(h[0]&31); f.appended = h[1];
    if (f.appended && f.kind != Ack) return false;
    f.session=session; f.link=link; f.revision=revision; f.seq=get(h+16,4);
    const uint8_t* b = h+20;
    Receipt& a=f.ack;
    Report& r=f.report;
    Reference& s=f.sync;
    switch (f.kind) {
      case Data:
        if (n < 5) return false;
        f.block.index=get(b,4); f.block.size=n-4;
        memcpy(f.block.bytes,b+4,n-4);
        break;
      case Ack:
        if (n != (f.appended ? 36u : 12u) || b[11] || b[9]>100) return false;
        a.base=get(b,4); a.map=b[4]; a.grant=get(b+5,4);
        a.queue=b[9]; a.status=b[10];
        if (a.grant<a.base) return false;
        if (f.appended) {
          r.base=get(b+12,4); r.map=get(b+16,4); r.window=get(b+20,2);
          r.rate=get(b+22,4); r.peak=b[26]; r.limit=b[27];
          r.serial=get(b+28,4); r.flags=get(b+32,2);
          if (r.peak>100 || r.limit>MaxHops || get(b+34,2)) return false;
        }
        break;
      case Sync:
        if (n!=24 || b[5]>1 || b[4]>=MaxHops) return false;
        s.cycle=get(b,4); s.phase=b[4]; s.hold=b[5]; s.error=get(b+6,2);
        s.end=get(b+8,8); s.id=get(b+16,4); s.age=get(b+20,4);
        break;
      case Poll: if (n) return false; break;
      case Start: case Complete: case Abort: case Release:
        if (n>Chunk) return false;
        f.block.size=n; memcpy(f.block.bytes,b,n);
        break;
      default: return false;
    }
    received=count;
    out=f;
    return true;
  }
};
} // namespace hsm
