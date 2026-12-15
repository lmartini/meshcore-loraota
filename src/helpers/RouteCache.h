#pragma once

#include <Packet.h>
#include <stdio.h>
#include <string.h>

namespace mesh {

// All state except the enable flag is volatile. Inbound observations must
// never be used backwards as TX paths. Only a peer's PATH advertises TX.
class RouteCache {
 public:
  static constexpr uint32_t WINDOW = 1500;
  static constexpr uint32_t FRESH = 30UL * 60 * 1000;
  enum Kind : uint8_t { MSG_ACK = 1, COMMAND_REPLY, LOGIN_REPLY, SERVER_ACK, REQ_REPLY };
  struct Stats {
    uint32_t observed, duplicates, improved, held, busy, ok, missed, switched;
  } stats{};
  bool enabled = false;

 private:
  struct Path {
    uint32_t stamp;
    uint8_t path[MAX_PATH_SIZE];
    uint8_t len, wins, misses, samples;
    int8_t snr;
    bool valid;
    bool same(const uint8_t* src, uint8_t n) const {
      return valid && n == len && !memcmp(path, src, bytes(n));
    }
  };
  struct Peer {
    uint8_t key[PUB_KEY_SIZE];
    uint32_t touched;
    bool used;
    Path rx[3], tx[3];
  } peers[4]{};
  struct Window {
    Packet* held;
    uint32_t start;
    uint8_t hash[MAX_HASH_SIZE], key[PUB_KEY_SIZE], header, width;
    uint16_t codes[2];
    uint8_t hops;
    int8_t snr;
    bool live;
  } windows[2]{};
  struct Trial {
    Path* path;
    uint32_t token, deadline;
    uint8_t kind;
  } trials[6]{};
  bool activeTrials = false;

  static unsigned bytes(uint8_t n) { return (n & 63) * (1 + (n >> 6)); }
  void retire(Path& p) {
    for (auto& t : trials) if (t.path == &p) t.path = nullptr;
    p.valid = false;
  }
  Peer& peer(const uint8_t* key, uint32_t now) {
    Peer* old = peers;
    for (auto& p : peers) {
      if (p.used && !memcmp(p.key, key, PUB_KEY_SIZE)) { p.touched = now; return p; }
      if (!p.used || (old->used && now-p.touched > now-old->touched)) old = &p;
    }
    for (auto& r : old->tx) retire(r);
    for (auto& r : old->rx) r.valid = false;
    memcpy(old->key, key, PUB_KEY_SIZE);
    old->used = true;
    old->touched = now;
    return *old;
  }
  static int quality(const Path& r) {
    return 4 * int(r.wins > 4 ? 4 : r.wins) - 32 * int(r.misses) - 3 * int(r.len & 63);
  }
  Path& remember(Path (&list)[3], const uint8_t* src, uint8_t n, uint32_t now) {
    Path* victim = list;
    for (auto& r : list) {
      if (r.same(src, n)) {
        if (now-r.stamp >= FRESH) { r.misses = r.wins = r.samples = 0; }
        r.stamp = now;
        return r;
      }
      if (!r.valid || (victim->valid && (now-r.stamp >= FRESH ||
          (now-victim->stamp < FRESH && (quality(r) < quality(*victim) ||
          (quality(r) == quality(*victim) && now-r.stamp > now-victim->stamp)))))) victim = &r;
    }
    retire(*victim);
    victim->valid = true;
    victim->stamp = now;
    victim->len = n;
    victim->wins = victim->misses = victim->samples = 0;
    memcpy(victim->path, src, bytes(n));
    return *victim;
  }
  void record(const uint8_t* key, const Packet& pkt, uint32_t now) {
    auto& r = remember(peer(key, now).rx, pkt.path, pkt.path_len, now);
    if (r.samples < 255) ++r.samples;
    r.snr = pkt._snr;
  }
 public:
  static bool better(const Packet& a, uint8_t hops, int8_t snr) {
    // SNR is in quarter dB, for the last hop only. Prefer a usable
    // final link, then fewer hops, then stronger last hop.
    if ((a._snr >= -32) != (snr >= -32)) return a._snr >= -32;
    if (a.getPathHashCount() != hops)
      return a.getPathHashCount() < hops;
    return a._snr > snr;
  }

  bool pending() const { return windows[0].held || windows[1].held; }
  bool resume(Packet* pkt) {
    for (auto& w : windows) if (w.held == pkt) {
      w.held = nullptr;
      w.live = false;
      return true;
    }
    return false;
  }
  // Called only after MAC verification. A true return transfers the
  // original packet to the existing timed RX queue, never an extra copy.
  bool begin(Packet* pkt, const uint8_t* key, uint32_t now, bool canHold) {
    if (!key || !pkt->isRouteFlood() || !Packet::isValidPathLen(pkt->path_len)) return false;
    ++stats.observed;
    record(key, *pkt, now);
    Window* slot = nullptr;
    for (auto& w : windows) {
      if (w.held) continue;
      if (!w.live || now-w.start >= WINDOW) { slot = &w; break; }
      if (!slot || now-w.start > now-slot->start) slot = &w;
    }
    if (!slot) { ++stats.busy; return false; }
    auto& w = *slot;
    w.live = true;
    w.start = now;
    w.header = pkt->header;
    w.width = pkt->getPathHashSize();
    w.hops = pkt->getPathHashCount();
    w.snr = pkt->_snr;
    if (pkt->hasTransportCodes()) memcpy(w.codes, pkt->transport_codes, sizeof(w.codes));
    memcpy(w.key, key, PUB_KEY_SIZE);
    if (enabled && canHold && pkt->getPathHashCount()) {
      w.held = pkt;
      ++stats.held;
      return true;
    }
    pkt->calculatePacketHash(w.hash);
    return false;
  }
  // Only for a duplicate of an already accepted local flood. Match
  // scope and encoding as well as message identity, even in monitor mode.
  void duplicate(const Packet& pkt, uint32_t now) {
    uint8_t digest[MAX_HASH_SIZE];
    bool hashed = false;
    for (auto& w : windows) {
      if (!w.live || w.header != pkt.header || w.width != pkt.getPathHashSize()) continue;
      if (now-w.start >= WINDOW) { w.live = false; continue; }
      if (pkt.hasTransportCodes() && memcmp(pkt.transport_codes, w.codes, sizeof(w.codes))) continue;
      auto first = w.held;
      if (first) {
        if (pkt.payload_len != first->payload_len || memcmp(pkt.payload, first->payload, pkt.payload_len)) continue;
      } else {
        if (!hashed) { pkt.calculatePacketHash(digest); hashed = true; }
        if (memcmp(digest, w.hash, sizeof(digest))) continue;
      }
      ++stats.duplicates;
      record(w.key, pkt, now);
      if (better(pkt, w.hops, w.snr)) {
        w.hops = pkt.getPathHashCount();
        w.snr = pkt._snr;
        ++stats.improved;
        if (!enabled || !first) return;
        first->path_len = Packet::copyPath(first->path, pkt.path, pkt.path_len);
        first->_snr = pkt._snr;
      }
      return;
    }
  }
  void learn(const uint8_t* key, const uint8_t* path, uint8_t len, uint32_t now) {
    if (Packet::isValidPathLen(len)) remember(peer(key, now).tx, path, len, now);
  }
  void cancel(const uint8_t* key) {
    for (auto& p : peers) if (p.used && !memcmp(p.key,key,PUB_KEY_SIZE))
      for (auto& r : p.tx) retire(r);
  }
  void set(bool on) {
    enabled = on;
    for (auto& t : trials) t.path = nullptr;
    if (on) for (auto& p : peers) for (auto& r : p.tx) r.misses = 0;
  }
  // Only track sends with an identifiable reply. Replacing an untagged
  // transaction cancels the old one instead of inventing a failure.
  template<class Contact>
  void track(const Contact& c, Kind kind, uint32_t token, uint32_t now, uint32_t timeout) {
    if (!Packet::isValidPathLen(c.out_path_len)) return;
    auto& r = remember(peer(c.id.pub_key, now).tx, c.out_path, c.out_path_len, now);
    Trial* slot = nullptr;
    for (auto& t : trials) {
      if (!t.path) slot = &t;
      else if (t.kind == kind && t.token == token && t.path == &r) {
        slot = &t; break;
      }
    }
    if (slot) {
      *slot = {&r, token, now+timeout, kind};
      activeTrials = true;
    }
    else ++stats.busy;
  }
  void success(Kind kind, uint32_t token, const uint8_t* key = nullptr) {
    for (auto& t : trials) if (t.path && kind == t.kind && t.token == token) {
      auto& r = *t.path;
      if (key) {
        bool match = false;
        for (auto& p : peers) if (p.used && !memcmp(p.key,key,PUB_KEY_SIZE))
          for (auto& x : p.tx) if (&x == &r) match = true;
        if (!match) continue;
      }
      if (r.wins < 255) ++r.wins;
      r.misses = 0;
      ++stats.ok;
      t.path = nullptr;
      return;
    }
  }
  // Caller resolves the full key again, so deleted/reordered contacts
  // and a newly installed path cannot be penalized by a late timeout.
  template<class Lookup, class Notify>
  void tick(uint32_t now, Lookup lookup, Notify notify) {
    if (!activeTrials) return;
    activeTrials = false;
    for (auto& t : trials) {
      if (!t.path) continue;
      if (int32_t(now-t.deadline) < 0) { activeTrials = true; continue; }
      auto& r = *t.path;
      t.path = nullptr;
      ++stats.missed;
      if (r.misses < 255) ++r.misses;
      if (!enabled || r.misses < 2) continue;
      for (auto& p : peers) for (auto& x : p.tx) if (&x == &r) {
        auto c = lookup(p.key);
        if (!c || !r.same(c->out_path,c->out_path_len)) continue;
        Path* best = nullptr;
        for (auto& a : p.tx) if (a.valid && &a != &r && now-a.stamp < FRESH &&
            a.misses < 2 && (!best || quality(a) > quality(*best))) best = &a;
        c->out_path_len = best ? Packet::copyPath(c->out_path,best->path,best->len) : 0xFF;
        ++stats.switched;
        notify(*c);
      }
    }
  }
 private:
  struct Row {
    const uint8_t *key, *path;
    const char* label;
    const Path* detail;
    uint8_t len;
  };
  static void format(char* out, Row row, unsigned index, unsigned count, unsigned page, uint32_t now) {
    unsigned size = bytes(row.len), start = (page-1)*24;
    if (page > 3 || (start && start >= size)) { strcpy(out,"ERR page"); return; }
    const auto k = row.key;
    int n = snprintf(out,128,"%u/%u %02X%02X%02X%02X%02X%02X %s %ux%u ",
        index,count,k[0],k[1],k[2],k[3],k[4],k[5],row.label,row.len&63,1+(row.len>>6));
    if (row.detail) {
      auto& d = *row.detail;
      if (d.samples)
        n += snprintf(out+n,128-n,"snr=%ddB n=%u ",int(d.snr)/4,d.samples);
      else n += snprintf(out+n,128-n,"ok=%u miss=%u ",d.wins,d.misses);
      n += snprintf(out+n,128-n,"%lus ",(unsigned long)((now-d.stamp)/1000));
    }
    if (!size) { strcpy(out+n,"zero-hop"); return; }
    if (size>24) n += snprintf(out+n,128-n,"p%u/%u ",page,(size+23)/24);
    static const char hex[] = "0123456789ABCDEF";
    for (unsigned i=start; i<size && i<start+24 && n<126; ++i) {
      out[n++] = hex[row.path[i]>>4];
      out[n++] = hex[row.path[i]&15];
    }
    out[n] = 0;
  }
 public:
  // Keep CLI parsing and companion reply tracking on the same spellings.
  static const char* arguments(const char* text) {
    if (!strncmp(text, "autoroute ", 10)) return text + 10;
    if (!strncmp(text, "ar ", 3)) return text + 3;
    return nullptr;
  }
  static bool isReadCommand(const char* text) {
    const char* args = arguments(text);
    return args && (!strcmp(args, "stats") || !strcmp(args, "flood") ||
        (!strncmp(args, "status", 6) && (!args[6] || args[6] == ' ')));
  }

  // Enumerate live saved routes first, including those loaded from flash
  // before the monitor ever saw a packet. No counter or LRU changes here.
  template<class Get, class Save>
  bool command(const char* cmd, char* out, bool admin, uint32_t now, int count, Get get, Save save, int floodRate = -1) {
    cmd = arguments(cmd);
    if (!cmd) return false;
    if (!admin) { strcpy(out,"ERR admin only"); return true; }
    if (!strcmp(cmd,"on") || !strcmp(cmd,"off")) {
      bool on = !strcmp(cmd,"on");
      if (enabled != on && !save(on)) { strcpy(out,"ERR saving autoroute setting"); return true; }
      if (enabled != on) set(on);
      strcpy(out,enabled ? "OK autoroute on" : "OK autoroute off");
      return true;
    }
    if (!strcmp(cmd,"stats")) {
      snprintf(out,128,"rx=%lu dup=%lu held=%lu better=%lu busy=%lu ok=%lu miss=%lu switch=%lu",
          (unsigned long)stats.observed,(unsigned long)stats.duplicates,(unsigned long)stats.held,
          (unsigned long)stats.improved,(unsigned long)stats.busy,(unsigned long)stats.ok,
          (unsigned long)stats.missed,(unsigned long)stats.switched);
      return true;
    }
    if (strncmp(cmd,"status",6) || (cmd[6] && cmd[6]!=' ')) {
      strcpy(out,"Use autoroute (ar) on|off|stats|status [index [page]]");
      if (floodRate >= 0) strcat(out, "|flood [0-255]|transit");
      return true;
    }
    cmd += 6;
    unsigned index = 0, page = 1, total = 0;
    auto number = [&cmd]() {
      unsigned v = 0;
      while (*cmd==' ') ++cmd;
      while (*cmd>='0' && *cmd<='9' && v<10000) v = v*10 + (*cmd++ - '0');
      return v;
    };
    if (*cmd) {
      index = number();
      if (*cmd==' ') page = number();
      if (*cmd || !index || page<1 || page>3) {
        strcpy(out,"ERR autoroute status [index [page]]"); return true;
      }
    }
    Row row{};
    auto add = [&](const uint8_t* key,const uint8_t* path,uint8_t len,const char* label,const Path* detail) {
      if (++total == (index ? index : 1)) row = {key,path,label,detail,len};
    };
    for (int i=0;i<count;i++) {
      auto c = get(i);
      if (!c || !Packet::isValidPathLen(c->out_path_len)) continue;
      const Path* detail = nullptr;
      for (auto& p : peers) if (p.used && !memcmp(c->id.pub_key,p.key,PUB_KEY_SIZE))
        for (auto& r : p.tx) if (r.same(c->out_path,c->out_path_len)) detail = &r;
      add(c->id.pub_key,c->out_path,c->out_path_len,"TX",detail);
    }
    for (auto& p : peers) if (p.used) {
      for (auto& r : p.tx) if (r.valid) {
        bool current = false;
        for (int i=0;i<count;i++) {
          auto c = get(i);
          if (c && !memcmp(c->id.pub_key,p.key,PUB_KEY_SIZE) && r.same(c->out_path,c->out_path_len)) {
            current = true; break;
          }
        }
        if (!current) add(p.key,r.path,r.len,now-r.stamp>=FRESH ? "OLD" : "ALT",&r);
      }
      for (auto& r : p.rx) if (r.valid) add(p.key,r.path,r.len,"RX",&r);
    }
    if (!index) {
      int n = snprintf(out,128,"autoroute %s rows=%u dup=%lu better=%lu",enabled?"on":"off",total,
          (unsigned long)stats.duplicates,(unsigned long)stats.improved);
      if (floodRate >= 0) n += snprintf(out+n,128-n," flood=%d/10s",floodRate);
      if (total) {
        char first[128];
        format(first,row,1,total,1,now);
        if (strlen(first) < 127u-unsigned(n)) snprintf(out+n,128-n,"\n%s",first);
        else snprintf(out+n,128-n,"\nUse autoroute status 1");
      }
    } else if (index>total) strcpy(out,"ERR no such route");
    else format(out,row,index,total,page,now);
    return true;
  }
};
}
