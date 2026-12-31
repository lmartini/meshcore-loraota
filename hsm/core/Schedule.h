#pragma once
#include "Speed.h"
#include <algorithm>

namespace hsm {
enum Mode : uint8_t { One=1, Three=3 };
constexpr Time Period = 10 * Second;
enum Interval { Outside, Timing, Control, Payload, Idle, Service, Tune };

struct Slot {
  Interval kind = Outside;
  Time start = 0, end = 0, reverse = 0;
  uint32_t cycle = 0;
  unsigned phase = 0;
};
struct Budget {
  uint32_t forward, reverse;
};
// Only level 3 is the numerical example in §5. Supply measured values on target.
constexpr Budget Example[] = {{196000,64000},{110000,34000},{65440,22560},
                              {32720,11280},{8000,4000}};

struct Plan {
  Mode mode = Three;
  Time epoch = 0, boundary = 0, expiry = 180*Second;
  uint32_t first = 0, frequency[3]{912000000,917000000,922000000};
  uint8_t revision = 1, level[Links]{};
  unsigned service = 1;
  uint32_t control = 0, retune = 0, guard = 1000, turnaround = 4000;
  uint32_t syncHop = 20000;
  Budget budget[Links]{};
  uint32_t duration[Links]{}, reverse[Links]{}, cycleUs = 0, cycles = 0;

  unsigned groups() const { return mode == Three ? 2 : Links; }
  unsigned group(unsigned link) const { return link % groups(); }
  uint32_t hz(unsigned link) const { return frequency[link % unsigned(mode)]; }
  Time stop() const { return Period - service*Second - 2*retune; }
  Time prefix(unsigned) const { return Time(syncHop)*Links; }
  Time span(unsigned i) const { return std::min<Time>(2*Second,stop()-control-i*2*Second); }
  unsigned count(unsigned i) const {
    return span(i) > prefix(i) ? unsigned((span(i)-prefix(i))/cycleUs) : 0;
  }
  uint32_t capacity(unsigned bytes = Chunk) const {
    return cycles * bytes / 10;
  }
  Time longestGap() const {
    return Period - ((stop()-control-1)/(2*Second))*(2*Second);
  }
  bool build(unsigned floor = 1, Time safeGap = 10*Second, Time minPacket = 0) {
    cycles=cycleUs=0;
    if ((mode != One && mode != Three) || !revision || !service || service < floor ||
        service > 5 || service*Second < minPacket || !guard || !syncHop ||
        boundary < epoch || (boundary-epoch)%Period || expiry <= boundary ||
        2*Time(retune)+control >= Period-service*Second || longestGap() > safeGap) return false;
    for (unsigned i=0; i<unsigned(mode); ++i) {
      if (!frequency[i]) return false;
      for (unsigned j=0; j<i; ++j) if (frequency[i]==frequency[j]) return false;
    }
    for (unsigned g=0; g<groups(); ++g) {
      uint32_t tx=0, rx=0;
      for (unsigned i=g; i<Links; i+=groups()) {
        if (level[i]>4 || !budget[i].forward || !budget[i].reverse) return false;
        tx=std::max(tx,budget[i].forward);
        rx=std::max(rx,budget[i].reverse);
      }
      Time us = Time(tx)+rx+turnaround+2*Time(guard);
      if (us + cycleUs > Period) return false;
      reverse[g]=guard+tx+turnaround;
      duration[g]=us;
      cycleUs+=us;
    }
    uint32_t total=0;
    for (unsigned i=0; i*2*Second<stop()-control; ++i) {
      if (prefix(i)>span(i)) return false;
      total+=count(i);
    }
    if (!total || (expiry-boundary-1)/Period >= (UINT32_MAX-first)/total) return false;
    cycles=total;
    return true;
  }

  // Absolute lookup. No accumulated timer error and no extension on lost ACK.
  Slot at(Time t) const {
    Slot s;
    if (!cycles || t<boundary || t>=expiry) return s;
    Time p=(t-boundary)/Period, base=boundary+p*Period, x=t-base;
    s.cycle=first+p*cycles;
    if (x>=stop()) {
      s.cycle+=cycles;
      s.kind=Tune;
      s.start=base+stop(); s.end=s.start+retune;
      if (t>=s.end) {
        s.kind=Service; s.start=s.end; s.end=base+Period-retune;
        if (t>=s.end) { s.kind=Tune; s.start=s.end; s.end=base+Period; }
      }
    } else if (x>=stop()-control) {
      s.kind=Control; s.cycle+=cycles;
      s.start=base+stop()-control; s.end=base+stop();
    } else {
      unsigned i=x/(2*Second);
      for (unsigned j=0; j<i; ++j) s.cycle+=count(j);
      s.start=base+i*2*Second;
      s.end=s.start+Time(syncHop)*Links;
      s.kind=Timing;
      if (s.end>expiry) {
        s.kind=Idle;
      } else if (t>=s.end) {
        unsigned k=(t-s.end)/cycleUs;
        s.start=s.end+k*cycleUs;
        s.cycle+=k;
        if (k>=count(i) || s.start+cycleUs>expiry) {
          s.kind=Idle;
          s.end=base+i*2*Second+span(i);
        } else {
          s.kind=Payload;
          while (s.phase+1<groups() && t>=s.start+duration[s.phase]) {
            s.start+=duration[s.phase++];
          }
          s.end=s.start+duration[s.phase];
          s.reverse=s.start+reverse[s.phase];
        }
      }
    }
    s.end=std::min(s.end,expiry);
    return s;
  }
  bool follows(const Plan& old, Time now) const {
    if (!cycles || old.revision==255 || revision!=old.revision+1 ||
        epoch!=old.epoch || expiry!=old.expiry || mode!=old.mode ||
        boundary<=now || boundary<=old.boundary || (boundary-old.boundary)%Period ||
        first!=old.first+(boundary-old.boundary)/Period*old.cycles) return false;
    for (unsigned i=0; i<3; ++i) if (frequency[i]!=old.frequency[i]) return false;
    return true;
  }
};

// Token is the authenticated plan digest handle supplied by the control layer.
// READY is a promise to stop, even when its return transmission was lost.
struct Revision {
  bool prepared=false, committed=false;
  uint64_t token=0;
  Plan next;
  bool prepare(const Plan& old, Plan p, Time now, uint64_t id, unsigned floor,
               Time safeGap, bool qualifiedAndFunded) {
    if (prepared || !qualifiedAndFunded || !id || !p.build(floor,safeGap) ||
        !p.follows(old,now)) return false;
    next=p; token=id; prepared=true;
    return true;
  }
  bool commit(uint8_t revision, uint64_t id, Time boundary, Time now) {
    if (!prepared || revision!=next.revision || token!=id ||
        boundary!=next.boundary || now>=boundary) return false;
    return committed=true;
  }
  bool advance(Plan& active, Time now) {
    if (!prepared || now<next.boundary) return true;
    if (!committed || now>=next.expiry) return false;
    active=next;
    prepared=committed=false;
    return true; // Caller must reacquire SYNC before payload.
  }
};

struct Backlog {
  unsigned growing=0, clear=0;
  // Zero requests immediate release.
  unsigned observe(unsigned current, unsigned floor, unsigned percent,
                   bool grew, bool dropped, bool complete, bool canWait=true) {
    growing=grew ? growing+1 : 0;
    clear=complete && !grew && !dropped && percent<20 ? clear+1 : 0;
    if ((dropped || percent>=80) && !canWait) return 0;
    if (current==5 && (dropped || growing>=2)) return 0;
    unsigned next=current;
    if (dropped || percent>=80) next=5;
    else if (percent>=50 || growing>=2) next=std::min(5u,current+1);
    else if (clear>=3 && current>floor) next=current-1;
    if (next!=current) growing=clear=0;
    return next;
  }
};
} // namespace hsm
