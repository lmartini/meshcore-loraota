#pragma once
#include "Frame.h"
#include <algorithm>

namespace hsm {
inline bool confirmed(uint32_t base, uint32_t map, uint32_t seq) {
  return seq<base || (seq>base && seq-base<=32 && (map & (1u<<(seq-base-1))));
}
struct Window {
  uint32_t base=0, map=0;
  bool seen(uint32_t seq) const { return confirmed(base,map,seq); }
  void mark(uint32_t seq) {
    if (seq==base && base!=UINT32_MAX) {
      ++base;
      while ((map&1) && base!=UINT32_MAX) { ++base; map>>=1; }
      map>>=1;
    } else if (seq>base && seq-base<=32) map|=1u<<(seq-base-1);
  }
};

struct Receiver {
  Window rx;
  uint32_t grant=16;
  unsigned duplicates=0;
  template<class Store>
  bool accept(uint32_t seq, const Block& b, uint32_t length, Store store, unsigned chunk=Chunk) {
    if (!chunk || chunk>Chunk || !length || b.index>(length-1)/chunk ||
        b.size!=std::min<uint32_t>(chunk,length-b.index*chunk)) return false;
    if (rx.seen(seq)) { ++duplicates; return true; }
    if (seq>=grant || seq-rx.base>=8 || !store(b)) return false;
    rx.mark(seq);
    return true;
  }
  void release(unsigned n) { grant+=std::min<uint32_t>(UINT32_MAX-grant,n); }
  Receipt receipt(unsigned percent) const {
    Receipt a;
    a.base=rx.base; a.map=uint8_t(rx.map); a.grant=grant; a.queue=percent;
    return a;
  }
};

// A bounded relay pool. Eight entries at its head form the selective-repeat
// window. Keep results in sequence order even when a later ACK arrives first.
template<unsigned Slots> class SendQueue {
  static_assert(Slots>=16,"initial grant must fit");
  struct Entry {
    Block block;
    uint8_t attempts=0, level=0;
    bool sent=false, done=false, due=false, repaired=false;
  };
  Entry queue[Slots]{};
  Entry& at(uint32_t seq) { return queue[seq%Slots]; }
public:
  uint32_t base=0, tail=0, issued=0, grant=0;
  unsigned peak=0;
  Speed speed;
  unsigned size() const { return tail-base; }
  unsigned percent() const { return (size()*100+Slots-1)/Slots; }
  bool push(const Block& b) {
    if (tail==UINT32_MAX || size()>=Slots) return false;
    Entry& e=at(tail++);
    e=Entry(); e.block=b;
    peak=std::max(peak,size());
    return true;
  }
  bool send(Frame& f, bool useCommitted=false) {
    if (speed.pending && (!useCommitted || speed.recovering)) return false;
    for (uint32_t i=base; i<tail && i-base<8 && i<grant; ++i) {
      Entry& e=at(i);
      if (e.done || e.due) continue;
      e.due=e.sent=true;
      ++e.attempts;
      e.level=speed.level;
      issued=std::max(issued,i+1);
      f.kind=Data; f.seq=i; f.block=e.block;
      return true;
    }
    return false;
  }
  unsigned acknowledge(const Receipt& a, bool complete=false) {
    if (a.base>issued || a.base<base || a.grant<a.base) return 0;
    grant=std::max(grant,a.grant);
    for (uint32_t i=base; i<issued; ++i) {
      Entry& e=at(i);
      if (e.sent && confirmed(a.base,a.map,i)) { e.done=true; e.due=false; }
    }
    uint32_t before=base;
    while (base<issued && at(base).done) {
      Entry& e=at(base++);
      speed.retire(!e.repaired && e.attempts==1,e.level);
    }
    if (base!=before) speed.progress(true,complete);
    return base-before;
  }
  // Called once at the reverse deadline for the burst, never on service breaks.
  unsigned expire(Time now) {
    unsigned failures=0;
    for (uint32_t i=base; i<issued; ++i) {
      Entry& e=at(i);
      if (!e.due) continue;
      e.due=false; e.repaired=true;
      speed.expired(now,e.attempts);
      ++failures;
    }
    if (speed.recovering) resetAttempts();
    return failures;
  }
  void resetAttempts() {
    for (uint32_t i=base; i<issued; ++i) {
      Entry& e=at(i);
      e.attempts=0; e.due=false;
    }
  }
};

using Sender=SendQueue<16>;

// Measure only sustained backlog. Idle gaps say nothing about link capacity.
// Sample over complete ten-second periods to include breaks and failed attempts.
struct Throughput {
  Time start=0;
  uint32_t bytes=0, measured=0;
  bool sampling=false;
  void observe(Time now, bool backlogged, uint32_t delivered) {
    if (!backlogged) { sampling=false; measured=0; return; }
    if (!sampling) { start=now; bytes=0; sampling=true; return; }
    bytes+=delivered;
    if (now-start>=10*Second) {
      measured=std::max<Time>(1,Time(bytes)*Second/(now-start));
      bytes=0; start=now;
    }
  }
  uint32_t estimate(uint32_t capacity) const {
    return measured ? std::min(measured,capacity) : capacity;
  }
};

inline void relay(Report& r, uint32_t capacity, uint8_t link, unsigned queue) {
  if (capacity<r.rate) { r.rate=capacity; r.limit=link; }
  if (queue>r.peak) r.peak=queue;
}

struct Pace {
  uint32_t cap=0, rate=0, serial=0, base=0, map=0, window=32;
  bool paused=false;
  Time feedback=0;
  // One opportunity per scheduled cycle. Capacity already includes control,
  // retuning and service time. Do not subtract those breaks a second time.
  uint32_t scheduled=0;
  uint64_t credit=0;
  void opportunity() {
    // Permit less than two frames of credit, including the next fraction.
    credit=std::min<uint64_t>(uint64_t(scheduled)+rate,credit+rate);
  }
  void plan(uint32_t capacity) {
    bool unrestricted=!paused && rate==cap;
    scheduled=capacity;
    cap=uint64_t(capacity)*4/5;
    rate=unrestricted ? cap : std::min(rate,cap);
    credit=scheduled;
  }
  bool report(const Report& r, Time now, uint32_t capacity) {
    if (r.serial<=serial || r.base<base || r.peak>100) return false;
    serial=r.serial; feedback=now;
    base=r.base; map=r.map; window=std::min<unsigned>(32,r.window);
    cap=uint64_t(std::min(r.rate,capacity))*4/5;
    rate=std::min(rate,cap);
    if (r.peak>=90) { rate=0; paused=true; }
    else if (paused) {
      if (r.peak<50) { paused=false; rate=cap/2; }
    } else if (r.peak>=70) rate/=2;
    else if (r.peak<50) rate=std::min(cap,rate+std::max<uint32_t>(1u,cap/20));
    return true;
  }
  bool ready(uint32_t index, Time now, Time expected) const {
    return rate && !paused && index>=base && index-base<window && credit>=scheduled &&
           now-feedback<3*expected;
  }
  void sent() {
    if (credit>=scheduled) credit-=scheduled;
  }
};

struct Repair {
  uint32_t missing=0;
  unsigned rounds=0;
  Time due=0;
  enum Action { Wait, Resend, Stop };
  Action check(const Report& r, Time now, Time roundTrip, bool recovering) {
    if (recovering || !r.map || r.base!=missing) {
      if (r.base!=missing) rounds=0;
      missing=r.base; due=now+roundTrip;
      return Wait;
    }
    if (!due) due=now+roundTrip;
    if (now<due) return Wait;
    if (rounds==3) return Stop;
    ++rounds;
    due=now+roundTrip;
    return Resend;
  }
};
} // namespace hsm
