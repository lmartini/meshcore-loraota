#pragma once
#ifdef RCLI
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "UTF8Helpers.h"

#ifndef RCLI_SESSIONS
#define RCLI_SESSIONS 16
#endif
#ifndef RCLI_PENDING
#define RCLI_PENDING 4
#endif
#ifndef RCLI_ACK_BASE_MS
#define RCLI_ACK_BASE_MS 2000UL
#endif
#ifndef RCLI_ACK_SIX_HOP_MS
#define RCLI_ACK_SIX_HOP_MS 4000UL
#endif
#ifndef RCLI_FLOOD_ACK_MS
#define RCLI_FLOOD_ACK_MS 6000UL
#endif

namespace rcli {
static const size_t KEY_SIZE = 32;
static const size_t EXT_SIZE = 12;
static const size_t MAX_RELIABLE_TEXT = 149;
static const uint32_t CACHE_MS = 600000UL;
static const uint8_t MAX_ATTEMPTS = 3;
static_assert(RCLI_SESSIONS > 0 && RCLI_PENDING > 0, "RCLI table sizes must be positive");
inline uint32_t get32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
inline void put32(uint8_t* p, uint32_t v) {
  for (unsigned i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i));
}
inline void extension(uint8_t* p, uint32_t nonce) {
  memcpy(p, "RCLI", 4);
  p[4] = 1;
  p[5] = 12;
  p[6] = 1;
  p[7] = 0;
  put32(p + 8, nonce);
}
inline bool parse(const uint8_t* p, size_t n, uint32_t& nonce) {
  if (n < EXT_SIZE || memcmp(p, "RCLI", 4) || p[4] != 1 || p[5] != 12 || !(p[6] & 1)) return false;
  nonce = get32(p + 8);
  return true;
}
inline bool trailer(const uint8_t* p, size_t n, size_t start, uint32_t& nonce) {
  if (start >= n) return false;
  const uint8_t* end = (const uint8_t*)memchr(p + start, 0, n - start);
  return end && parse(end + 1, n - size_t(end + 1 - p), nonce);
}
// Negotiated CLI packets carry binary metadata after the text terminator.
// Validate the text and encryption padding separately from that metadata.
inline bool validTextPayload(const uint8_t* p, size_t n, size_t start) {
  if (start > n) return false;
  uint32_t nonce;
  if (!trailer(p, n, start, nonce))
    return mesh::isValidUtf8TextAndPadding(p + start, n - start);
  const uint8_t* end = (const uint8_t*)memchr(p + start, 0, n - start);
  size_t textLen = size_t(end - (p + start));
  if (textLen > MAX_RELIABLE_TEXT ||
      !mesh::isValidUtf8TextAndPadding(p + start, textLen)) return false;
  for (size_t i = size_t(end + 1 - p) + EXT_SIZE; i < n; ++i)
    if (p[i] != 0) return false;
  return true;
}
inline uint32_t timeout(uint8_t path) {
  if (path == 0xFF) return RCLI_FLOOD_ACK_MS;
  // Six hops take 2 seconds each way, plus a 2-second scheduling margin.
  // A zero-repeater route still crosses one physical radio link.
  uint8_t hops = path & 63;
  return RCLI_ACK_BASE_MS + (RCLI_ACK_SIX_HOP_MS * (hops ? hops : 1) + 5UL) / 6UL;
}
inline uint32_t totalTimeout(uint8_t path) {
  return timeout(path) + 2 * RCLI_FLOOD_ACK_MS + 2000UL;
}
struct Session {
  bool used = false, ready = false;
  uint8_t key[KEY_SIZE];
  uint32_t nonce = 0;
};
class Sessions {
  Session entries[RCLI_SESSIONS];
  unsigned cursor = 0;

 public:
  Session* find(const uint8_t* key) {
    for (auto& e : entries)
      if (e.used && !memcmp(e.key, key, KEY_SIZE)) return &e;
    return nullptr;
  }
  unsigned readyCount() const {
    unsigned n=0; for (const auto& e:entries) if(e.used && e.ready) ++n;
    return n;
  }
  void clear(const uint8_t* key) {
    auto e = find(key);
    if (e) e->used = false;
  }
  void set(const uint8_t* key, uint32_t nonce, bool ready) {
    auto e = find(key);
    if (!e) {
      e = &entries[cursor];
      cursor = (cursor + 1) % RCLI_SESSIONS;
    }
    memcpy(e->key, key, KEY_SIZE);
    e->nonce = nonce;
    e->ready = ready;
    e->used = true;
  }
  bool supports(const uint8_t* key, uint32_t nonce) {
    auto e = find(key);
    return e && e->ready && e->nonce == nonce;
  }
  bool confirm(const uint8_t* key, const uint8_t* data, size_t len) {
    auto e = find(key);
    uint32_t nonce;
    if (!e) return false;
    e->ready = len >= 25 && data[4] == 0 && parse(data + 13, len - 13, nonce) && nonce == e->nonce;
    return e->ready;
  }
};
struct Reply {
  bool used = false, active = false, replyFlood = false;
  uint8_t key[KEY_SIZE];
  uint32_t nonce = 0, requestTime = 0, replyTime = 0;
  uint32_t born = 0, lastSend = 0, wait = 0;
  uint8_t attempts = 0, hashSize = 1;
  uint32_t acks[MAX_ATTEMPTS] = {};
  bool ackValid[MAX_ATTEMPTS] = {};
  char command[161] = {}, text[161] = {};
};
class Replies {
  Reply entries[RCLI_PENDING];

 public:
  Reply* find(const uint8_t* key, uint32_t nonce, uint32_t timestamp, const char* text) {
    for (auto& e : entries)
      if (e.used && e.nonce == nonce && e.requestTime == timestamp &&
          !memcmp(e.key, key, KEY_SIZE) && !strcmp(e.command, text))
        return &e;
    return nullptr;
  }
  void cancel(const uint8_t* key) {
    for (auto& e : entries)
      if (e.used && !memcmp(e.key, key, KEY_SIZE)) e = Reply();
  }
  Reply* reserve(uint32_t now) {
    Reply* candidate = nullptr;
    for (auto& e : entries) {
      if (e.used && uint32_t(now - e.born) >= CACHE_MS) e = Reply();
      if (!e.used) {
        candidate = &e;
        break;
      }
      if (!e.active && (!candidate || uint32_t(now - e.born) > uint32_t(now - candidate->born)))
        candidate = &e;
    }
    if (candidate) {
      *candidate = Reply();
      candidate->used = true;
      candidate->born = now;
    }
    return candidate;
  }
  Reply* due(uint32_t now) {
    for (auto& e : entries) {
      if (e.used && uint32_t(now - e.born) >= CACHE_MS) {
        e = Reply();
        continue;
      }
      if (!e.active || (e.wait && uint32_t(now - e.lastSend) < e.wait)) continue;
      if (e.attempts >= MAX_ATTEMPTS) {
        e.active = false;
        continue;
      }
      return &e;
    }
    return nullptr;
  }
  // Snapshot only: do not expire, retransmit or acknowledge entries here.
  void pendingStats(const uint8_t* key, uint32_t now, unsigned& total,
                    unsigned& peer, unsigned& attempts) const {
    total=peer=attempts=0;
    for(const auto& e:entries) {
      if(!e.used || !e.active || uint32_t(now-e.born)>=CACHE_MS) continue;
      if(e.attempts>=MAX_ATTEMPTS && uint32_t(now-e.lastSend)>=e.wait) continue;
      ++total;
      if(!key || !memcmp(e.key,key,KEY_SIZE)) {
        ++peer; if(e.attempts>attempts) attempts=e.attempts;
      }
    }
  }
  bool ack(uint32_t value) {
    for (auto& e : entries)
      if (e.used)
        for (unsigned i = 0; i < e.attempts; ++i)
          if (e.ackValid[i] && e.acks[i] == value) {
            e.active = false;
            return true;
          }
    return false;
  }
};
class Received {
  struct Seen {
    bool used = false;
    uint8_t key[KEY_SIZE];
    uint32_t nonce, time, digest, at;
  };
  Seen entries[32];
  unsigned cursor = 0;

 public:
  bool duplicate(const uint8_t* key, uint32_t nonce, uint32_t timestamp, uint32_t digest,
                 uint32_t now) {
    for (auto& e : entries)
      if (e.used && uint32_t(now - e.at) < CACHE_MS && e.nonce == nonce && e.time == timestamp &&
          e.digest == digest && !memcmp(e.key, key, KEY_SIZE))
        return true;
    auto& e = entries[cursor];
    cursor = (cursor + 1) % 32;
    e.used = true;
    memcpy(e.key, key, KEY_SIZE);
    e.nonce = nonce;
    e.time = timestamp;
    e.digest = digest;
    e.at = now;
    return false;
  }
};
}  // namespace rcli
#endif
