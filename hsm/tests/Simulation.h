#pragma once
#include "Clock.h"
#include "Flow.h"
#include "Frequency.h"
#include "Session.h"
#include "Crypto.h"
#include <array>
#include <random>
#include <vector>
#include <cstdio>
#include <string>

namespace sim {
using namespace hsm;

struct Options {
  Mode mode=Three;
  unsigned bytes=100000, seed=1, loss=0, ackLoss=0, drift=20;
  unsigned lease=180, service=1, backlog=0, resume=0;
  bool reverse=false, gfsk=false, trace=false, critical=false;
  std::string fault;
};
struct Stats {
  Time elapsed=0, idle=0, service=0;
  Time away[Nodes]{}, tx[Nodes]{};
  unsigned drops=0, backlogPeak=0, probes=0, blocked=0;
  Time setup=0;
  Mode mode=Three;
  unsigned delivered=0, retries=0, duplicates=0, peak=0, changes=0, missed=0;
  unsigned maxService=0, suppressed=0, recoveries=0, maxResidual=0;
  unsigned frames[Links]{};
  bool verified=false, restored=false, receipt=false;
  Reason reason=None;
  double rate() const { return elapsed ? double(delivered)*Second/elapsed : 0; }
};
struct Station {
  Session session;
  Grant grant;
  Ledger book;
  Clock clock;
  Revision revision;
  int ppm=0;
  Time local(Time t) const {
    return t+offset+int64_t(t)*ppm/1000000;
  }
  Time offset=0;
};
struct Hop {
  Sender sender;
  Receiver receiver;
  Wire data, reply;
  Report pending;
  Throughput loaded;
  uint32_t sentReport=0, ackSeq=0;
  unsigned tries=0;
  bool qualified=false;
};
class Network {
  Options opt;
  Stats stats;
  Plan plan;
  Limits limits;
  Station site[Nodes];
  Hop hop[Links];
  Window sink;
  Pace pace;
  Repair repair;
  Backlog ordinary;
  std::mt19937 rng;
  std::vector<uint8_t> file, output;
  uint32_t next=0, reference=0, serial=0, lastBase=0;
  unsigned floor=1, demand=1, queued=0, accepted=0;
  Time lastReport=0, now=0;
  bool running=false, runningStarted=false, revisionFailed=false;
  static constexpr Time Epoch=Second;
  unsigned station(unsigned i) const { return opt.reverse ? Links-i : i; }
  unsigned link(unsigned i) const { return opt.reverse ? Links-1-i : i; }
  bool chance(unsigned pct) { return pct && rng()%100<pct; }
  void log(const char* event, unsigned i, unsigned value) const {
    if (opt.trace) std::printf("%10.6f  %-13s %u  %u\n",
        double(now-Epoch)/Second,event,i,value);
  }
  void budgets(Plan& p) {
    for (unsigned i=0; i<Links; ++i) {
      p.budget[i]=Example[p.level[i]];
      if (opt.fault=="slow" && p.level[i]==3 && now<Epoch+60*Second) {
        if (i==2) p.budget[i]={190000,54000};
        if (i==1) p.budget[i]={39863,11280};
      }
    }
  }
  void charge(unsigned n, Time cost, Time end) {
    auto& s=site[n];
    if (!s.session.fits(s.book,end,cost)) throw std::runtime_error("TX budget");
    s.session.tx+=cost;
  }
  // START, COMPLETE and RELEASE are logical path transactions. Their bodies
  // are lab-only assignments. Control latency is not an RF measurement.
  bool control(Kind kind, bool alongData, uint32_t value) {
    for (unsigned k=0;k<Links;++k) {
      unsigned i=alongData ? k : Links-1-k;
      Frame f;
      f.kind=kind; f.session=1; f.link=i+1; f.revision=plan.revision;
      f.seq=reference;
      f.block.size=8;
      put(f.block.bytes,1,4); // Object ID
      put(f.block.bytes+4,value,4);
      Wire& wire=alongData ? hop[i].data : hop[i].reply;
      if (i==2 && ((kind==Start && opt.fault=="start") ||
                   (kind==Release && opt.fault=="release"))) {
        wire.drop(f); return false;
      }
      Frame in=wire.pass(f);
      if (in.kind!=kind || in.block.size!=8 || get(in.block.bytes,4)!=1 ||
          get(in.block.bytes+4,4)!=value) return false;
    }
    return true;
  }
  void setup() {
    floor=std::max(opt.service,opt.critical ? 3u : 1u);
    demand=stats.maxService=plan.service=floor;
    stats.mode=plan.mode=opt.mode;
    SitePool pool[Nodes];
    for (auto& s:pool) s.eligible=7;
    if (opt.fault=="no-channel") pool[3].eligible=0;
    uint8_t qualified[Links]{};
    for (;;) {
      auto channels=hsm::select(pool,plan.frequency,3,plan.mode,1000000,opt.reverse);
      Trial tests;
      for (unsigned i=0;i<Links;++i) {
        tests.forward[i]=tests.reverse[i]=15;
        tests.concurrent[i]=(opt.fault=="interference" && i==2) ? 0 : 15;
      }
      if (channels.found && tests.qualify(plan.mode,qualified)) {
        for (unsigned i=0;i<unsigned(plan.mode);++i) plan.frequency[i]=channels.hz[i];
        break;
      }
      if (plan.mode==One) { stop(Fault); return; }
      stats.mode=plan.mode=One;
    }
    plan.boundary=plan.epoch=Epoch;
    plan.expiry=Epoch+opt.lease*Second;
    plan.control=400000;
    plan.retune=5000;
    budgets(plan);
    if (!plan.build(floor,7*Second)) throw std::runtime_error("infeasible plan");
    // Extended synthetic limits for long benchmarks only.
    limits.session=std::max(limits.session,opt.lease*Second);
    limits.user=std::max(limits.user,limits.session);
    limits.site=std::max(limits.site,limits.session);
    limits.tx=std::max(limits.tx,limits.session);
    Route route;
    route.revision=1;
    for (unsigned i=0;i<Nodes;++i) route.node[i].key[0]=i+1;
    Request r;
    r.client=route.node[0]; r.counter=r.session=r.route=r.object=1;
    r.length=opt.bytes; r.modes=3; r.reverse=opt.reverse; r.duration=opt.lease*Second;
    for (unsigned i=0; i<Nodes; ++i) {
      Station& s=site[i];
      s.offset=12345*i;
      s.ppm=i ? int(opt.drift)*(i%2 ? 1 : -1) : 0;
      Calibration samples;
      for (unsigned j=1; j<=5; ++j) {
        Time t=10000*j;
        samples.sample(j,j,true,t,s.local(t+80),s.local(t+1080),t+1160);
      }
      int64_t offset=0;
      uint32_t path=0;
      if (!samples.estimate(offset,path,100)) { stop(Fault); return; }
      s.clock.calibrate(s.local(50000),offset,path);
      bool capable=route.valid(r.route,opt.fault=="legacy" ? 55 : 63);
      if (!s.grant.login(r.client,0,true,true,!(opt.fault=="login" && i==3)) ||
          !s.grant.authorize(r,0,true) ||
          !s.session.reserve(r,s.grant,s.book,limits,0,r.duration,r.duration,capable)) {
        stop(Fault); return;
      }
    }
    for (State phase:{Ready,Tested,Armed}) {
      for (unsigned i=0;i<Nodes;++i) {
        Station& s=site[i];
        bool lost=i==3 && ((phase==Ready && opt.fault=="setup") ||
                 (phase==Tested && opt.fault=="test") || (phase==Armed && opt.fault=="arm"));
        if (lost) {
          now=s.session.deadline;
          stop(s.session.poll(now)); return;
        }
        if (!s.session.advance(phase,0,true)) { stop(Fault); return; }
      }
    }
    for (unsigned i=0;i<Nodes;++i) {
      if (i==3 && opt.fault=="initial-commit") break;
      if (!site[i].session.commit(site[i].grant,plan,0)) { stop(Fault); return; }
    }
    now=Epoch;
    site[0].clock.ppm=0;
    for (unsigned i=0;i<Links;++i) {
      Hop& h=hop[i];
      h.sender.grant=h.receiver.grant;
      if (!h.sender.speed.configure(qualified[i],opt.gfsk ? 31 : 15)) {
        stop(Fault); return;
      }
    }
    sink.base=next=pace.base=lastBase=opt.resume/Chunk;
    std::copy_n(file.begin(),opt.resume,output.begin());
    pace.plan(plan.capacity());
    lastReport=pace.feedback=now;
    running=runningStarted=true;
  }
  void stop(Reason why) {
    running=false;
    stats.reason=why;
    stats.setup=runningStarted ? Epoch : now;
    stats.elapsed=now-stats.setup;
    stats.restored=true;
    for (unsigned n=0;n<Nodes;++n) {
      Station& s=site[n];
      s.session.finish(now,why,s.book,limits);
      stats.away[n]=s.session.away;
      stats.tx[n]=s.session.tx;
      stats.restored &= !s.book.busy && !s.session.off && s.session.state==Normal;
    }
    for (auto& h:hop) {
      stats.peak=std::max(stats.peak,h.sender.peak);
      stats.duplicates+=h.receiver.duplicates;
    }
    unsigned end=std::min<uint64_t>(opt.bytes,uint64_t(sink.base)*Chunk);
    stats.delivered=end>opt.resume ? end-opt.resume : 0;
    stats.verified=why==Released && file==output;
  }
  bool usable(unsigned n, Time end) {
    if (!n) return true;
    Clock& c=site[n].clock;
    if (c.state==Tracking || c.state==Holdover) {
      Time at=std::max(now,c.master);
      Time err=c.read(site[n].local(at));
      unsigned residual=unsigned(err>at ? err-at : at-err);
      stats.maxResidual=std::max(stats.maxResidual,residual);
      if (residual>c.error(at)) {
        log("outside-bound",n,residual);
        c.inhibit(now);
      }
    }
    return c.permit(now,end,0,100,plan.guard);
  }
  void sync(const Slot& slot) {
    ++reference;
    for (unsigned n=1; n<Nodes; ++n) {
      auto& parent=site[n-1].clock;
      auto& child=site[n].clock;
      unsigned i=link(n-1);
      Time end=slot.start+(n-1)*plan.syncHop+9680+plan.guard;
      bool dropped=(n==2 && ((opt.fault=="partition" && reference>=3) ||
                             (opt.fault=="sync" && reference==3) ||
                             (opt.fault=="rejoin" && reference>=3 && reference<=6)));
      bool tx=usable(n-1,end);
      if (tx) charge(n-1,9680,end);
      if (!tx) {
        child.miss(); ++stats.missed;
        continue;
      }
      Frame f;
      f.kind=Sync; f.session=1; f.link=i+1; f.revision=plan.revision; f.seq=reference;
      Reference& r=f.sync;
      r.cycle=slot.cycle; r.end=end;
      r.hold=n>1 && parent.state==Holdover;
      r.id=n>1 ? parent.serial : reference;
      r.age=n>1 ? parent.age(end) : end-slot.start;
      r.error=n>1 ? parent.error(end) : 0;
      Wire& wire=opt.reverse ? hop[i].reply : hop[i].data;
      if (dropped) {
        wire.drop(f); child.miss(); ++stats.missed;
        continue;
      }
      Frame incoming=wire.pass(f);
      if (!child.receive(incoming,true,reference,slot.cycle,end,site[n].local(end+80),plan.guard)) {
        child.miss(); ++stats.missed;
      }
    }
    // Never treat a partial COMMIT or a holdover reference as authorization
    // for the first DATA slot of a new plan.
    for (unsigned n=1;n<Nodes;++n)
      if (site[n].clock.state!=Tracking || site[n].clock.serial!=reference) return;
    if (site[0].session.state==Acquisition) {
      if (!control(Start,true,opt.resume/Chunk) || !control(Start,false,opt.resume/Chunk)) return;
      for (auto& s:site)
        if (!s.session.start(slot.end,true,opt.resume)) throw std::runtime_error("START");
      for (auto& h:hop) h.sender.speed.progress(opt.resume!=0);
    }
    for (auto& h:hop) h.qualified=true;
  }
  bool store(unsigned i, const Block& b) {
    if (i+1<Links) return hop[i+1].sender.push(b);
    if (sink.seen(b.index)) return true;
    if (b.index-sink.base>=32) return false;
    std::copy_n(b.bytes,b.size,output.begin()+b.index*Chunk);
    sink.mark(b.index);
    ++accepted;
    return true;
  }
  void enqueue(uint32_t index) {
    Block b;
    b.index=index;
    b.size=std::min<unsigned>(Chunk,opt.bytes-index*Chunk);
    std::copy_n(file.begin()+index*Chunk,b.size,b.bytes);
    if (!hop[0].sender.push(b)) throw std::runtime_error("source overflow");
  }
  void source() {
    auto& s=hop[0].sender;
    pace.opportunity();
    if (s.size() || s.speed.pending || s.tail>=s.grant) return;
    const Time transit=plan.cycleUs*Links+plan.service*Second+Second;
    Report gap;
    gap.base=pace.base; gap.map=pace.map;
    bool recovering=false;
    for (auto& h:hop) recovering|=h.sender.speed.recovering;
    auto action=repair.check(gap,now,2*transit,recovering);
    if (action==Repair::Stop) { stop(Fault); return; }
    if (action==Repair::Resend) { enqueue(gap.base); return; }
    if (uint64_t(next)*Chunk<opt.bytes && pace.ready(next,now,transit)) {
      enqueue(next++);
      pace.sent();
    }
  }
  void feedback(unsigned i, Frame& reply) {
    Hop& h=hop[i];
    if (i+1==Links && (accepted>=8 || now-lastReport>=Second ||
         (sink.base!=lastBase && uint64_t(sink.base)*Chunk>=opt.bytes))) {
      Report& r=h.pending;
      r.serial=++serial; r.base=lastBase=sink.base; r.map=sink.map;
      r.rate=plan.capacity(); r.limit=Links;
      lastReport=now; accepted=0;
    }
    if (h.pending.serial>h.sentReport) {
      reply.appended=true;
      reply.report=h.pending;
      h.sentReport=h.pending.serial;
    }
  }
  void acceptReport(unsigned i, Report r) {
    relay(r,hop[i].loaded.estimate(plan.capacity()),i+1,hop[i].sender.percent());
    if (i) {
      if (r.serial>hop[i-1].pending.serial) hop[i-1].pending=r;
    } else if (pace.report(r,now,plan.capacity())) {
      uint32_t bytes=std::min<uint64_t>(opt.bytes,uint64_t(r.base)*Chunk);
      for (auto& s:site) s.session.progress(now,bytes);
    }
  }
  void exchange(unsigned i, const Slot& slot) {
    unsigned a=station(i), b=station(i+1);
    if (!hop[i].qualified) { ++stats.suppressed; return; }
    if (!usable(a,slot.end) || !usable(b,slot.end)) { ++stats.suppressed; return; }
    if (site[a].clock.error(slot.end)+site[b].clock.error(slot.end)+100>=plan.guard) {
      site[std::max(a,b)].clock.inhibit(now);
      ++stats.suppressed;
      return;
    }
    if (!i) source();
    if (!running) return;
    Hop& h=hop[i];
    Frame f;
    f.session=1; f.revision=plan.revision; f.link=i+1;
    bool backlogged=h.sender.size()>1 && !h.sender.speed.pending;
    uint32_t delivered=0;
    // Stall forwarding beyond the middle hop for a bounded interval. Keep
    // scheduling POLL and reports even after all downstream credits are used.
    bool stall=opt.fault=="stall" && i==3 && now>=Epoch+11*Second && now<Epoch+19*Second;
    bool payload=!stall && h.sender.send(f);
    if (!payload && h.sender.size() && h.sender.base>=h.sender.grant) ++stats.blocked;
    bool received=true, lost=false;
    if (payload) {
      if (h.sender.speed.level!=plan.level[i]) throw std::runtime_error("wrong profile");
      ++stats.frames[i];
      ++h.tries;
      log("DATA",i+1,f.seq);
      log("frequency-Hz",i+1,plan.hz(i));
      lost=chance(opt.loss) || (i==2 && ((opt.fault=="data" && h.tries==1) ||
           (opt.fault=="weak" && plan.level[i]==3 && h.tries<=6) ||
           (opt.fault=="blackout" && h.tries<=10)));
      charge(a,plan.budget[i].forward,slot.end);
    } else {
      f.kind=Poll; f.seq=slot.cycle;
      charge(a,8000,slot.end);
    }
    if (lost) { h.data.drop(f); received=false; }
    else {
      Frame in=h.data.pass(f);
      if (payload) {
        uint32_t old=h.receiver.rx.base;
        received=h.receiver.accept(in.seq,in.block,opt.bytes,
          [&](const Block& block){ return store(i,block); });
        if (i+1==Links) h.receiver.release(h.receiver.rx.base-old);
      }
    }
    if (received) {
      Frame ack;
      ack.kind=Ack; ack.link=i+1; ack.session=1; ack.revision=plan.revision;
      ack.seq=++h.ackSeq;
      ack.ack=h.receiver.receipt(i+1==Links ? 0 : hop[i+1].sender.percent());
      feedback(i,ack);
      charge(b,plan.budget[i].reverse,slot.end);
      if (!(chance(opt.ackLoss) || (payload && opt.fault=="ack" && i==2 && h.tries==1))) {
        Frame reply=h.reply.pass(ack);
        unsigned freed=h.sender.acknowledge(reply.ack,
             payload && f.block.index==(opt.bytes-1)/Chunk && reply.ack.base>f.seq);
        delivered=freed*Chunk;
        if (i) hop[i-1].receiver.release(freed);
        if (reply.appended) acceptReport(i,reply.report);
      } else h.reply.drop(ack);
    }
    h.loaded.observe(slot.end,backlogged,delivered);
    bool wasRecovering=h.sender.speed.recovering;
    stats.retries+=h.sender.expire(slot.end);
    if (!wasRecovering && h.sender.speed.recovering) ++stats.recoveries;
    if (h.sender.speed.pending && payload) log("request",i+1,h.sender.speed.target);
  }
  void revise(const Slot& slot) {
    Plan nextPlan=plan;
    nextPlan.boundary=plan.epoch+((now-plan.epoch)/Period+1)*Period;
    if (nextPlan.boundary>=plan.expiry) return;
    nextPlan.first=slot.cycle;
    nextPlan.service=demand;
    bool changed=demand!=plan.service;
    for (unsigned i=0; i<Links; ++i) {
      Speed& speed=hop[i].sender.speed;
      if (speed.pending && speed.target==4 && !speed.probes) {
        if (!usable(station(i),slot.end) || !usable(station(i+1),slot.end)) continue;
        for (unsigned k=0; k<3; ++k) {
          Frame query;
          query.kind=Poll; query.session=1; query.revision=plan.revision;
          query.link=i+1; query.seq=k+1;
          charge(station(i),Example[4].forward,slot.end);
          Frame response=hop[i].data.pass(query);
          response.kind=Ack;
          response.ack=hop[i].receiver.receipt(0);
          charge(station(i+1),Example[4].reverse,slot.end);
          bool lost=opt.fault=="probe" && k==2 && i==2 && !stats.recoveries;
          if (lost) hop[i].reply.drop(response);
          bool pass=!lost && hop[i].reply.pass(response).seq==k+1;
          ++stats.probes;
          speed.trial(slot.end,pass);
          if (!pass) { ++stats.recoveries; break; }
        }
      }
      if (speed.eligible(nextPlan.boundary)) {
        nextPlan.level[i]=speed.target;
        changed=true;
      }
    }
    budgets(nextPlan);
    if (opt.fault=="slow" && now>=Epoch+60*Second && plan.budget[2].forward==190000)
      changed=true;
    if (!changed) return;
    if (plan.revision==255) { stop(PlanLoss); return; }
    ++nextPlan.revision;
    bool all=true;
    for (unsigned i=0; i<Nodes; ++i) {
      if (i==3 && opt.fault=="prepare") { all=false; continue; }
      bool ready=site[i].revision.prepare(plan,nextPlan,now,nextPlan.revision,floor,7*Second,
                   site[i].session.fits(site[i].book,nextPlan.boundary,0));
      if (!ready || (i==3 && opt.fault=="ready")) all=false;
    }
    revisionFailed=!all;
    if (all) for (unsigned i=0; i<Nodes; ++i) {
      if (i==3 && opt.fault=="commit") continue;
      if (!site[i].revision.commit(nextPlan.revision,nextPlan.revision,
                                   nextPlan.boundary,slot.end)) revisionFailed=true;
    }
  }
  void activate() {
    if (revisionFailed) { stop(PlanLoss); return; }
    if (!site[0].revision.prepared) return;
    Plan p;
    for (auto& s:site) {
      p=plan;
      if (!s.revision.advance(p,now)) { stop(PlanLoss); return; }
    }
    if (p.service!=plan.service) ordinary=Backlog();
    plan=p;
    ++stats.changes;
    stats.maxService=std::max(stats.maxService,plan.service);
    log("revision",plan.revision,plan.service);
    for (unsigned i=0; i<Links; ++i) {
      auto& h=hop[i];
      h.qualified=false;
      h.loaded=Throughput();
      // Reports about an obsolete plan cannot throttle the replacement.
      h.sentReport=h.pending.serial;
      bool recovery=h.sender.speed.recovering;
      if (h.sender.speed.activate(now,plan.level[i])) {
        log("activated",i+1,plan.level[i]);
        if (recovery) {
          h.sender.resetAttempts();
          h.sender.speed.progress(h.receiver.rx.base>0 || opt.resume>0);
        }
      }
    }
    lastReport=now-Second;
    pace.plan(plan.capacity());
  }
  void service() {
    unsigned before=queued;
    unsigned total=queued+opt.backlog;
    bool dropped=total>64;
    queued=std::min(total,64u);
    stats.drops+=total-queued;
    stats.backlogPeak=std::max(stats.backlogPeak,queued);
    queued-=std::min(queued,5*plan.service);
    unsigned wanted=ordinary.observe(plan.service,floor,(std::min(total,64u)*100)/64,
                                     queued>before,dropped,true);
    if (!wanted) stop(Overload);
    else if (!site[0].revision.prepared || site[0].revision.next.service==plan.service)
      demand=wanted;
  }
public:
  explicit Network(Options o) : opt(o),rng(o.seed),file(o.bytes),output(o.bytes) {
    if (!o.bytes || o.resume>=o.bytes || o.resume%Chunk || o.drift>10000)
      throw std::runtime_error("invalid transfer parameters");
    for (auto& v:file) v=uint8_t(rng());
  }
  Stats run() {
    setup();
    while (running) {
      if (now>=plan.expiry) { stop(Lease); break; }
      if (now>Epoch && (now-Epoch)%Period==0) activate();
      if (!running) break;
      if (opt.fault=="initial-commit") {
        // Only A through C received COMMIT. They stay in acquisition. The
        // remaining provisional locks expire on the normal channel.
        for (unsigned n=0;n<3;++n) {
          site[n].session.poll(now);
          site[n].session.radio(now,true);
        }
        now=site[0].session.due();
        stop(site[0].session.poll(now)); break;
      }
      Slot slot=plan.at(now);
      if (slot.end<=now || slot.start!=now) throw std::runtime_error("slot overrun");
      Time cutoff=slot.end;
      for (auto& s:site) {
        Reason why=s.session.poll(now);
        if (why!=None) { stop(why); break; }
        if (s.clock.timedOut(now)) { stop(ClockLoss); break; }
        cutoff=std::min(cutoff,s.session.due());
        if (s.clock.state==Silent) cutoff=std::min(cutoff,s.clock.lost+10*Second);
        s.session.radio(now,slot.kind!=Service);
        if (!s.session.fits(s.book,slot.end,0)) { stop(BudgetExceeded); break; }
      }
      if (!running) break;
      if (cutoff<slot.end) {
        if (slot.kind==Service) stats.service+=cutoff-now;
        now=cutoff;
        Reason why=site[0].session.poll(now);
        stop(why==None ? ClockLoss : why); break;
      }
      switch (slot.kind) {
        case Timing: sync(slot); break;
        case Payload:
          for (unsigned i=slot.phase; i<Links && running; i+=plan.groups())
            exchange(i,slot);
          break;
        case Idle: stats.idle+=slot.end-now; break;
        case Control:
          if (site[0].session.state==Active && hop[0].qualified) revise(slot);
          break;
        case Service: stats.service+=slot.end-now; break;
        default: break;
      }
      if (!running) break;
      now=slot.end;
      if (slot.kind==Service && slot.end-slot.start==plan.service*Second) service();
      if (!running) break;
      if (opt.fault=="revoke" && now>=Epoch+3*Second) stop(site[3].session.poll(now,true));
      else if (opt.fault=="cancel" && now>=Epoch+3*Second) stop(Cancelled);
      else if (opt.fault=="reset" && now>=Epoch+3*Second) {
        site[3].book.restart(now,limits); stop(Fault);
      } else if (uint64_t(pace.base)*Chunk>=file.size()) {
        bool drained=true;
        for (auto& h:hop) drained &= !h.sender.size();
        if (drained) {
          if (file!=output || !control(Complete,false,opt.bytes)) stop(Fault);
          else {
            stats.receipt=control(Release,!opt.reverse,opt.bytes) &&
                          control(Release,opt.reverse,opt.bytes);
            stop(Released);
          }
        }
      }
    }
    return stats;
  }
};
} // namespace sim
