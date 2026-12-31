#pragma once
#include "Schedule.h"
#include <string.h>

namespace hsm {
struct Identity {
  uint8_t key[32]{};
  bool operator==(const Identity& other) const { return !memcmp(key,other.key,32); }
  bool valid() const { return !(*this==Identity()); }
};
struct Route {
  Identity node[Nodes];
  uint32_t revision=0;
  bool valid(uint32_t expected, unsigned capableMask) const {
    if (!revision || revision!=expected || capableMask!=(1u<<Nodes)-1) return false;
    for (unsigned i=0; i<Nodes; ++i) {
      if (!node[i].valid()) return false;
      for (unsigned j=0; j<i; ++j) if (node[i]==node[j]) return false;
    }
    return true;
  }
};
struct Request {
  Identity client;
  uint32_t session=0, route=0, object=0, length=0;
  uint64_t counter=0;
  Time duration=0;
  uint8_t modes=0, application=0;
  bool reverse=false;
  bool operator==(const Request& r) const {
    return client==r.client && session==r.session && route==r.route && object==r.object &&
           length==r.length && counter==r.counter && duration==r.duration &&
           modes==r.modes && application==r.application && reverse==r.reverse;
  }
};
struct Grant {
  Identity client;
  Time until=0, pendingUntil=0;
  uint64_t counter=0;
  Request cached;
  bool valid(const Identity& who, Time now) const {
    return who.valid() && who==client && now<until;
  }
  // An adapter authenticates the single-use challenge before creating a grant.
  bool login(Identity who, Time now, bool enabled, bool passwordSet, bool authorized,
             Time lifetime=3600*Second) {
    if (!enabled || !passwordSet || !authorized || !who.valid() ||
        lifetime>UINT64_MAX-now) return false;
    *this=Grant();
    client=who;
    until=lifetime ? now+lifetime : UINT64_MAX;
    return true;
  }
  bool authorize(const Request& r, Time now, bool verified, Time setup=30*Second) {
    if (!verified || !valid(r.client,now) || r.counter<=counter || !r.length ||
        !r.session || !r.route || !r.object || !r.modes || (r.modes&~3u) || !r.duration ||
        !setup || setup>UINT64_MAX-now) return false;
    cached=r; counter=r.counter; pendingUntil=now+setup;
    return true;
  }
};

struct Limits {
  Time session=180*Second, site=600*Second, user=300*Second, cooldown=60*Second;
  Time tx=600*Second;
};

// Persistent image. Use a trusted monotonic accounting clock across boots.
// An interval ages out one hour after its END (conservative at the edge).
struct Ledger {
  struct Charge {
    Identity who;
    Time end=0, away=0, tx=0;
  };
  Charge history[24]{}, hold;
  Time blockedUntil=0;
  unsigned slot=0;
  bool busy=false;
  Time available(const Identity& who, Time now, const Limits& l, bool rf=false) const {
    Time site=rf ? l.tx : l.site, personal=l.user;
    for (const auto& c:history) if (c.end && now<c.end+3600*Second) {
      site-=std::min(site,rf ? c.tx : c.away);
      if (who==c.who) personal-=std::min(personal,c.away);
    }
    if (busy) {
      site-=std::min(site,rf ? hold.tx : hold.away);
      if (who==hold.who) personal-=std::min(personal,hold.away);
    }
    return rf ? site : std::min(site,personal);
  }
  bool reserve(const Identity& who, Time now, Time away, Time tx, const Limits& l) {
    if (busy || !who.valid() || now<blockedUntil || !away ||
        away>available(who,now,l) || tx>available(who,now,l,true)) return false;
    for (slot=0; slot<24; ++slot) {
      if (!history[slot].end || now>=history[slot].end+3600*Second) {
        hold.who=who; hold.away=away; hold.tx=tx;
        return busy=true;
      }
    }
    return false;
  }
  void settle(Time now, Time away, Time tx, Time cooldown) {
    if (!busy) return;
    hold.end=std::max<Time>(1,now); hold.away=away; hold.tx=tx;
    if (away || tx) history[slot]=hold;
    blockedUntil=now+cooldown;
    busy=false;
  }
  void restart(Time now, const Limits& l) {
    if (busy) settle(now,hold.away,hold.tx,l.cooldown);
  }
};

enum State { Normal, Reserved, Ready, Tested, Armed, Committed, Acquisition, Active };
enum Reason { None, Released, SetupTimeout, StartTimeout, NoProgress, Lease,
              Revoked, Cancelled, ClockLoss, PlanLoss, Overload, BudgetExceeded, Fault };
struct Session {
  State state=Normal;
  Reason reason=None;
  Request request;
  Time deadline=0, epoch=0, expiry=0, progressAt=0, departed=0, away=0, tx=0;
  uint32_t checkpoint=0;
  bool off=false;

  bool reserve(const Request& r, Grant& grant, Ledger& book, const Limits& l,
               Time now, Time hold, Time rf, bool routeAndNeighborVerified) {
    if (!routeAndNeighborVerified) return false;
    if (state!=Normal) return state<=Armed && now<deadline && request==r;
    if (now>=grant.pendingUntil || !(r==grant.cached) || !grant.valid(r.client,now) ||
        r.duration>l.session || !book.reserve(r.client,now,hold,rf,l)) return false;
    *this=Session();
    request=r; state=Reserved; deadline=grant.pendingUntil;
    grant.pendingUntil=0;
    return true;
  }
  bool advance(State next, Time now, bool verified) {
    if (!verified || now>=deadline || state<Reserved || next>Armed) return false;
    if (next==state) return true;
    if (int(next)!=int(state)+1) return false;
    state=next;
    return true;
  }
  bool commit(const Grant& grant, Plan p, Time now) {
    if (state!=Armed || now>=deadline || now>=p.epoch || p.epoch>=deadline ||
        !grant.valid(request.client,now) || !(grant.cached==request) ||
        !p.build() || p.first || p.boundary!=p.epoch || p.revision!=1 ||
        p.expiry-p.epoch>request.duration || !(request.modes&(p.mode==One ? 1 : 2)))
      return false;
    for (auto level:p.level) if (level!=0) return false;
    epoch=p.epoch; expiry=p.expiry; state=Committed;
    return true;
  }
  bool start(Time now, bool synchronizedAndConfirmed, uint32_t resume) {
    if (state!=Acquisition || !synchronizedAndConfirmed || now>=epoch+20*Second ||
        now<epoch || now>=expiry || resume>request.length) return false;
    checkpoint=resume; progressAt=now; state=Active;
    return true;
  }
  void progress(Time now, uint32_t verifiedBytes) {
    if (state==Active && verifiedBytes>checkpoint && verifiedBytes<=request.length &&
        now<progressAt+120*Second && now<expiry) {
      checkpoint=verifiedBytes;
      progressAt=now;
    }
  }
  Time due() const {
    if (state==Normal) return UINT64_MAX;
    if (state<Committed) return deadline;
    if (state==Acquisition) return std::min(expiry,epoch+20*Second);
    if (state==Active) return std::min(expiry,progressAt+120*Second);
    return expiry;
  }
  Reason poll(Time now, bool revoked=false) {
    if (state==Normal) return None;
    if (revoked) return Revoked;
    if (state<Committed) return now>=deadline ? SetupTimeout : None;
    if (now>=expiry) return Lease;
    if (state==Committed && now>=epoch) state=Acquisition;
    if (state==Acquisition && now>=epoch+20*Second) return StartTimeout;
    if (state==Active && now>=progressAt+120*Second) return NoProgress;
    return None;
  }
  void radio(Time now, bool unavailable) {
    if (off==unavailable) return;
    if (off) away+=now-departed;
    else departed=now;
    off=unavailable;
  }
  bool fits(const Ledger& book, Time throughRestoration, Time extraTx) const {
    return book.busy && away<=book.hold.away &&
           (!off || (throughRestoration>=departed &&
                     throughRestoration-departed<=book.hold.away-away)) &&
           tx<=book.hold.tx && extraTx<=book.hold.tx-tx;
  }
  // Call after restoration. Keep terminal status until a new reservation.
  void finish(Time now, Reason why, Ledger& book, const Limits& l) {
    if (state==Normal) return;
    radio(now,false);
    book.settle(now,away,tx,state>=Acquisition ? l.cooldown : 0);
    reason=why; state=Normal;
  }
};
} // namespace hsm
