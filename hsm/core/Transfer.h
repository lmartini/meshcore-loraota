#pragma once
#include "Flow.h"
#include "Schedule.h"

// Runtime shared by the board and the independent-node link tests.
// All times below are milliseconds from an authenticated ten-second boundary.
namespace hsm { namespace live {
constexpr unsigned MaxBytes=8192, MaxImage=0x330000, PeriodMs=10000, Margin=60, Lead=18, Wave=105;
// The streaming receiver and the relay queue have distinct lifetimes and
// capacities. Keep ordinary HSM objects and the legacy grant unchanged.
#if defined(HSM_REPEATER) && defined(ESP32) && !defined(HSM_TEST_SMALL_RING)
constexpr unsigned RelaySlots=80, LocalBytes=MaxBytes;
#elif defined(HSM_REPEATER)
constexpr unsigned RelaySlots=48, LocalBytes=16384;
#else
constexpr unsigned RelaySlots=16, LocalBytes=MaxBytes;
#endif
constexpr unsigned LargeRing=65536;
enum Stage : uint8_t { Offer, ReadyPath, CommitPath, BeginPath, Beacon, Solo, Paired, Fast, File, Gap, Direct, Home };
struct Manifest {
  uint32_t id=0, hz[3]{};
  uint32_t length=0;
  uint16_t seconds=0;
  uint8_t hops=0, pos=0, mode=0, reverse=0, floor=0;
  uint8_t digest[32]{};
  bool stream=false, continuous=false;
  bool valid() const {
    if ((continuous && (!stream || reverse || seconds<60)) || !id || !length || length>MaxImage || seconds<30 || seconds>3600 ||
        !hops || hops>MaxHops || pos>hops || (mode!=1 && mode!=3) ||
        (mode==3 && hops<3) || reverse>1 || floor<1 || floor>5) return false;
    for (unsigned i=0;i<mode;i++) {
      if (!hz[i]) return false;
      for (unsigned j=0;j<i;j++) if (hz[i]==hz[j]) return false;
    }
    return true;
  }
  unsigned source() const { return reverse ? hops : 0; }
  unsigned sink() const { return hops-source(); }
  unsigned sender(unsigned i) const { return reverse ? hops-i : i; }
  unsigned receiver(unsigned i) const { return reverse ? hops-i-1 : i+1; }
  unsigned ordinal() const { return reverse ? hops-pos : pos; }
  unsigned physical(unsigned i) const { return reverse ? hops-1-i : i; }
};

struct Event {
  Stage stage=Gap;
  unsigned start=0,end=0,link=0,level=0,from=0,to=0;
  uint32_t hz=0;
  bool reply=false;
  bool involved(unsigned me) const { return stage<Gap && (me==from || me==to); }
};

struct Timeline {
  unsigned directMs=1400;
  unsigned service=1, firstGroup=0, firstProbe=0, dataPeriod=0;
  // Keep concurrent transmitters on distinct centers even beyond six links.
  static unsigned groups(const Manifest& m) {
    return m.mode==1 ? m.hops : (m.hops<=6 ? 2 : 4);
  }
  static bool split(const Manifest& m) { return m.hops>5; }
  static unsigned control(const Manifest& m,unsigned p) {
    if (!split(m)) return 4*m.hops*Wave;
    return (p==0 ? 2 : 3)*m.hops*Wave;
  }
  uint8_t levels[MaxHops]{};
  unsigned close() const { return PeriodMs-1000*service-2*Margin; }
  static unsigned span(unsigned level,bool reply) {
    // Full 240 byte DATA and 72 byte ACK plus two-sided radio guards.
    const unsigned forward[]={235,146,103,72}, backward[]={105,78,64,52};
    return reply ? backward[level] : forward[level];
  }
  static Event wave(const Manifest& m,Stage s,unsigned start,unsigned t) {
    Event e;
    unsigned k=(t-start)/Wave;
    bool back=s==ReadyPath || s==BeginPath;
    e.stage=s; e.start=start+k*Wave; e.end=e.start+Wave;
    e.link=back ? m.hops-1-k : k;
    e.from=e.link+unsigned(back); e.to=e.link+unsigned(!back);
    e.hz=m.hz[0];
    return e;
  }
  unsigned group(const Manifest& m,Stage stage,unsigned g,unsigned start,unsigned t,Event& e) const {
    unsigned stride=stage==Solo ? m.hops : groups(m);
    unsigned a=0,b=0;
    for (unsigned i=g;i<m.hops;i+=stride) {
      unsigned l=stage==Fast ? 3 : stage==File ? levels[i] : 0;
      a=std::max(a,span(l,false)); b=std::max(b,span(l,true));
    }
    if (t>=start && t<start+a+b) {
      e.start=t<start+a ? start : start+a;
      e.end=t<start+a ? start+a : start+a+b;
      e.reply=t>=start+a;
      for (unsigned i=g;i<m.hops;i+=stride) {
        if (m.sender(i)!=m.pos && m.receiver(i)!=m.pos) continue;
        e.stage=stage; e.link=m.physical(i);
        e.level=stage==Fast ? 3 : stage==File ? levels[i] : 0;
        e.from=e.reply ? m.receiver(i) : m.sender(i);
        e.to=e.reply ? m.sender(i) : m.receiver(i);
        e.hz=m.hz[i%m.mode];
        break;
      }
    }
    return a+b;
  }
  // Every peer reserves the same silent interval following the control
  // sweep. Even ten links at the five-second service floor leave room
  // for one robust HSM DATA/ACK pair and one direct LoRaOTA exchange.
  unsigned dataStart(const Manifest& m) const {
    unsigned controlMs=4*m.hops*Wave;
    if (!m.stream) return controlMs;
    unsigned pair=span(0,false)+span(0,true);
    return std::min(close()-pair,controlMs+directMs);
  }
  // Retain the phase 6 periodic clock refresh on the original short paths.
  Event shortPath(const Manifest& m,unsigned t) const {
    Event e;
    unsigned x=dataStart(m), width=0;
    for (unsigned g=0;g<groups(m);g++) width+=group(m,File,g,0,PeriodMs,e);
    while (x<close()) {
      unsigned stop=std::min(x+std::max(2000u,width+m.hops*Wave),close());
      if (t<stop) {
        if (x+m.hops*Wave>stop) return e;
        if (t<x+m.hops*Wave) return wave(m,Beacon,x,t);
        x+=m.hops*Wave;
        x+=((t-x)/width)*width;
        if (x+width<=stop)
          for (unsigned g=0;g<groups(m);g++) x+=group(m,File,g,x,t,e);
        return e;
      }
      x=stop;
    }
    return e;
  }
  // Pack complete DATA/ACK pairs. A short tail stays idle. The cursor advances
  // only on a service boundary, identically on every node, even after erasures.
  unsigned payload(const Manifest& m,unsigned p,unsigned t,Event& e) const {
    const bool training=p<dataPeriod;
    unsigned x=training ? (p>1 ? m.hops*Wave : control(m,p)) : dataStart(m);
    unsigned cursor=training ? firstProbe : firstGroup;
    unsigned count=groups(m);
    while (x<close()) {
      Stage stage=File;
      unsigned g=cursor;
      if (training) {
        if (g<m.hops) stage=Solo;
        else {
          g-=m.hops;
          if (m.mode==3 && g<count) stage=Paired;
          else {
            if (m.mode==3) g-=count;
            if (g>=count) break;
            stage=Fast;
          }
        }
      }
      Event pair;
      unsigned width=group(m,stage,g,x,t,pair);
      if (x+width>close()) break;
      if (t<x+width) { e=pair; break; }
      x+=width;
      cursor=training ? cursor+1 : (cursor+1)%count;
    }
    return cursor;
  }
  void advance(const Manifest& m,unsigned p) {
    if (!p && split(m)) return;
    Event ignored;
    unsigned cursor=payload(m,p,PeriodMs,ignored);
    if (p<dataPeriod) {
      firstProbe=cursor;
      if (cursor==m.hops+groups(m)*(m.mode==3 ? 2 : 1)) dataPeriod=p+1;
    } else firstGroup=cursor;
  }
  unsigned controlEnd(const Manifest& m,unsigned p) const {
    if (p>=dataPeriod) return 4*m.hops*Wave;
    return p>1 ? m.hops*Wave : control(m,p);
  }
  Event at(const Manifest& m,unsigned p,unsigned t) const {
    Event e;
    unsigned width=m.hops*Wave;
    if (t>=close()) { e.stage=Home; e.start=close(); e.end=PeriodMs; return e; }
    if (t<controlEnd(m,p)) {
      unsigned pass=t/width;
      if (split(m) && p && p<dataPeriod) {
        // Reacquire timing before forwarding the retained commit or probes.
        if (!pass) return wave(m,Beacon,0,t);
        return wave(m,Stage(pass+1),pass*width,t);
      }
      return wave(m,Stage(pass),pass*width,t);
    }
    if (p>=dataPeriod && t<dataStart(m)) {
      e.stage=Direct; e.start=controlEnd(m,p); e.end=dataStart(m);
      return e;
    }
    // A full short-path round plus its extra beacon may no longer fit
    // beside Direct. Carry the next whole pair across periods instead.
    if (!m.stream && !split(m) && p>=dataPeriod) return shortPath(m,t);
    if (p || !split(m)) payload(m,p,t,e);
    return e;
  }
};

struct Decision {
  uint8_t level[MaxHops]{}, floor=1, service=1, complete=0, peak=0, limiting=0, load=0;
  // Upper six bits of the load byte are unused by legacy decisions. The
  // sink requests a direct interval in 50 ms units, committed by every hop.
  uint8_t direct=0;
  uint32_t progress=0;
  bool valid(const Manifest& m) const {
    if ((direct && (!m.continuous || direct<7 || direct>63)) || !floor || floor>5 || service<floor || service>5 || complete>1 ||
        progress>m.length || (complete && progress!=m.length) || peak>100 || load>3 || limiting>m.hops) return false;
    for (auto l:level) if (l>3) return false;
    return true;
  }
  void write(Frame& f) const {
    f.block.size=MaxHops+10;
    auto p=f.block.bytes;
    memcpy(p,level,MaxHops); p+=MaxHops; p[0]=floor; p[1]=service; p[2]=complete;
    p[3]=peak; p[4]=limiting; put(p+5,progress,4); p[9]=load | (direct<<2);
  }
  bool read(const Frame& f,const Manifest& m) {
    if (f.block.size!=MaxHops+10) return false;
    auto p=f.block.bytes;
    memcpy(level,p,MaxHops); p+=MaxHops; floor=p[0]; service=p[1]; complete=p[2];
    peak=p[3]; limiting=p[4]; progress=get(p+5,4); load=p[9]&3; direct=p[9]>>2;
    return valid(m);
  }
};

class Node {
  Backlog backlog;
  Decision proposal;
  uint8_t localService=1, localPeak=0, lastQueue=0, load=0;
  uint8_t trained=0, pass=0;
  bool ackDue=false, sent=false;
  uint32_t feedback=0, nextBlock=0;
  uint32_t ackSeq=0, probeSeq=0;
  unsigned pacing=0;
  Report downstream;
  Window stored;
  unsigned index() const { return m.ordinal(); }
  bool source() const { return m.pos==m.source(); }
  bool sink() const { return m.pos==m.sink(); }
  unsigned bytes() const { return std::min<uint32_t>(m.length,stored.base*Chunk); }
  uint8_t mask(Stage s) const { return s==Solo ? 1 : s==Paired ? 2 : 4; }
  bool ready() const { return verified && (!m.stream || drained); }
  bool collect() {
    if (!localService || (period>=timeline.dataPeriod && !sink() && (trained&(m.mode==3 ? 3 : 1))!=(m.mode==3 ? 3 : 1))) return false;
    if (sink()) {
      proposal.progress=m.stream ? retired : bytes(); proposal.complete=ready();
      if (m.continuous) {
        // Give the last hop roughly one fast DATA/ACK slot per queued
        // LoRaOTA block plus retune/ACK margin. Backlog at slower profiles
        // increases this request. Timeline always reserves service and a pair.
        unsigned queued=bytes()-retired;
        proposal.direct=uint8_t(std::min(63u,7+(queued+223)/224));
      }
    }
    if (!sink()) {
      auto& s=tx.speed;
      if (period==timeline.dataPeriod) s.configure((trained&4) ? 15 : 1,15);
      proposal.level[index()]=s.eligible(Time(period)*Period) ? s.target : s.level;
    }
    proposal.floor=std::max(proposal.floor,m.floor);
    if (localService>proposal.service) { proposal.service=localService; proposal.limiting=m.pos; }
    if (localPeak>proposal.peak) { proposal.peak=localPeak; proposal.limiting=m.pos; }
    proposal.load|=load;
    if (!m.pos && period) {
      proposal.service=backlog.observe(timeline.service,proposal.floor,proposal.peak,
                                       proposal.load&1,proposal.load&2,true);
      if (!proposal.service) return false;
    }
    return true;
  }
  bool apply() {
    if (!proposal.valid(m) || proposal.service<m.floor || proposal.service<localService ||
        proposal.progress<progress || (sink() && proposal.complete!=ready())) return false;
    if (!sink()) {
      auto& s=tx.speed;
      unsigned next=proposal.level[index()];
      if (s.eligible(Time(period)*Period) ? !s.activate(Time(period)*Period,next) : next!=s.level) return false;
    }
    if (proposal.progress>progress) { progress=proposal.progress; changed=period; }
    if (period<timeline.dataPeriod) changed=period;
    // HSM-1 at ten links may need five periods for a single circuit.
    if (period-changed>=12+2u*m.hops) return false;
    timeline.service=(!period && Timeline::split(m)) ? 5 : proposal.service;
    if (m.continuous) {
      if (!proposal.direct) return false;
      timeline.directMs=50u*proposal.direct;
    }
    memcpy(timeline.levels,proposal.level,MaxHops);
    limiting=proposal.limiting;
    complete=proposal.complete;
    return true;
  }
  bool advance(Stage stage) {
    if (stage==Offer && m.pos==m.hops && !collect()) return false;
    if (stage==ReadyPath && !m.pos && (!collect() || !apply())) return false;
    if (stage==CommitPath && !apply()) return false;
    pass=unsigned(stage)+1;
    if (m.pos==m.hops && (stage==Offer || stage==CommitPath)) ++pass;
    if (!m.pos && stage==ReadyPath) ++pass;
    return true;
  }
public:
  Manifest m;
  Timeline timeline;
  SendQueue<RelaySlots> tx;
  Receiver rx;
  unsigned period=0,progress=0,changed=0,limiting=0;
  unsigned dataSent=0, retrans=0;
  bool verified=false,complete=false,failed=false;
  // Stream offsets are relative to this reservation. Only an authenticated
  // LoRaOTA acknowledgement retires bytes and reopens the upstream window.
  unsigned retired=0;
  bool drained=false;
  static_assert(MaxBytes>=33*Chunk,"stream window must fit with partial retirement");
  unsigned ringSize=MaxBytes;
  void readRing(unsigned at,uint8_t* dst,unsigned len) const {
    unsigned start=at%ringSize, first=std::min(len,ringSize-start);
    memcpy(dst,buffer()+start,first);
    memcpy(dst+first,buffer(),len-first);
  }
  uint8_t object[LocalBytes]{};
  uint8_t* external=nullptr;
#ifdef HSM_FILE_SOURCE
  // Source only. Retries use the existing TX queue. Refill with whole HSM blocks.
  void* reader=nullptr;
  bool (*readAt)(void*,uint32_t,uint8_t*,unsigned)=nullptr;
  uint32_t fileBase=0, cachedAt=0, cachedBytes=0;
  uint8_t fileDigest[32]{};
  bool readBlock(Block& b) {
    uint32_t at=b.index*Chunk;
    if (at<cachedAt || at+b.size>cachedAt+cachedBytes) {
      cachedAt=at;
      cachedBytes=std::min<unsigned>(MaxBytes/Chunk*Chunk,m.length-at);
      if (!readAt(reader,fileBase+at,object,cachedBytes)) return false;
    }
    memcpy(b.bytes,object+(at-cachedAt),b.size);
    return true;
  }
#endif
  uint8_t* buffer() { return external ? external : object; }
  const uint8_t* buffer() const { return external ? external : object; }
  // The owner constructs a new Node in static storage for each fresh grant.
  void begin(const Manifest& route) {
    m=route; localService=m.floor;
    timeline.service=Timeline::split(m) ? 5 : m.floor;
    timeline.dataPeriod=UINT32_MAX;
    if (m.continuous) {
      if (sink()) ringSize=LocalBytes;
      else if (!source()) rx.grant=RelaySlots;
    }
    tx.grant=16; tx.speed.configure(1,15);
    downstream.rate=UINT32_MAX;
    pass=0;
  }
  bool active() const {
    if (failed) return false;
    if (!period && Timeline::split(m)) return pass==(m.pos ? 2 : 3);
    return pass==4;
  }
  bool timingReady() const { return active() || (period==1 && Timeline::split(m) && pass==(m.pos ? 2 : 3)); }
  unsigned storedBytes() const { return bytes(); }
  bool nextPeriod(unsigned queue,bool dropped) {
    if (!active() || complete || queue>100) return false;
    timeline.advance(m,period);
    if (period>=timeline.dataPeriod) load=0;
    load|=(queue>lastQueue ? 1 : 0) | (dropped ? 2 : 0);
    localPeak=std::max(localPeak,uint8_t(queue)); lastQueue=queue;
    if (!localService) return false;
    ++period;
    if (period>=timeline.dataPeriod) {
      if (period>timeline.dataPeriod) {
        localPeak=queue;
        load=(load&1) | (dropped ? 2 : 0);
      }
      pass=0; proposal=Decision();
    } else if (period==1 && !m.pos) timeline.service=proposal.service;
    ackDue=sent=false;
    return true;
  }
  // Control sweeps run in physical path order even for a reverse object.
  bool build(const Event& e,Frame& f) {
    if (failed || !e.involved(m.pos) || e.from!=m.pos) return false;
    f.session=m.id; f.link=e.link+1; f.revision=uint8_t(period%255+1);
    if (e.stage<=Beacon) {
      if (e.stage!=Beacon) {
        if (pass!=unsigned(e.stage)+(e.stage==Offer && !m.pos ? 0u : 1u)) return false;
        if (!m.pos && e.stage==Offer) pass=1;
      } else if (!timingReady()) return false;
      f.kind=Start; f.seq=period*PeriodMs+e.start;
      proposal.write(f);
      return true;
    }
    if (!active() || complete) return false;
    if (e.reply) {
      if (!ackDue) return false;
      ackDue=false;
      f.kind=Ack; f.seq=ackSeq; f.ack=rx.receipt(tx.percent());
      f.appended=true;
      if (sink()) {
        f.report.base=m.stream ? retired/Chunk : stored.base;
        // The base rounds down, so reserve space for one partial chunk.
        // This is independent of the 32-bit out-of-order receipt bitmap.
        if (m.continuous) f.report.window=ringSize/Chunk-1;
        f.report.map=m.stream ? 0 : stored.map;
        f.report.serial=++feedback; f.report.rate=UINT32_MAX;
      } else {
        f.report=downstream;
        f.report.peak=std::max<unsigned>(f.report.peak,tx.percent());
      }
      return true;
    }
    if (e.stage!=File) {
      f.kind=Start; f.seq=probeSeq=period*PeriodMs+e.start;
      f.block.size=Chunk; f.block.bytes[0]=uint8_t(e.stage);
      return true;
    }
    if (source()) {
#ifdef HSM_FILE_SOURCE
      if (!reader && m.length>MaxBytes && !external) return false;
#else
      if (m.length>MaxBytes && !external) return false;
#endif
      pacing=std::min(8u,pacing+unsigned(downstream.peak>=90 ? 0 : downstream.peak>=70 ? 2 : m.continuous ? 5 : 4));
      if (pacing>=5 && tx.size()<8 && nextBlock*Chunk<m.length &&
          nextBlock<downstream.base+(m.continuous ? downstream.window : 32u) && !tx.speed.recovering) {
        Block b;
        b.index=nextBlock; b.size=std::min<unsigned>(Chunk,m.length-nextBlock*Chunk);
#ifdef HSM_FILE_SOURCE
        if (reader) {
          if (!readBlock(b)) { failed=true; return false; }
        } else
#endif
        memcpy(b.bytes,buffer()+nextBlock*Chunk,b.size);
        if (tx.push(b)) { ++nextBlock; pacing-=5; }
      }
    }
    if (!tx.send(f,true)) { f.kind=Poll; f.seq=period*PeriodMs+e.start; }
    else { sent=true; ++dataSent; }
    return true;
  }
  template<class Verify>
  bool receive(const Event& e,const Frame& f,Verify verify) {
    if (!e.involved(m.pos) || e.to!=m.pos || failed || f.session!=m.id ||
        f.link!=e.link+1 || f.revision!=period%255+1) return false;
    if (e.stage<=Beacon) {
      if (f.kind!=Start || f.seq!=period*PeriodMs+e.start) return false;
      if (e.stage==Beacon) return timingReady();
      if (pass!=unsigned(e.stage)) return false;
      Decision d;
      if (!d.read(f,m)) return false;
      if (e.stage==BeginPath && (memcmp(d.level,proposal.level,MaxHops) ||
          d.direct!=proposal.direct || d.service!=proposal.service || d.complete!=proposal.complete ||
          d.progress!=proposal.progress)) return false;
      proposal=d;
      if (e.stage==ReadyPath && m.pos && !collect()) { failed=true; return false; }
      if (!advance(e.stage)) { failed=true; return false; }
      return true;
    }
    if (!active() || complete) return false;
    if (e.reply) {
      if (f.kind!=Ack || !f.appended) return false;
      if (e.stage!=File) {
        if (f.seq!=probeSeq) return false;
        trained|=mask(e.stage); return true;
      }
      if (f.report.serial>downstream.serial) downstream=f.report;
      unsigned freed=tx.acknowledge(f.ack,source() && nextBlock*Chunk>=m.length && f.ack.base==tx.tail);
      if (!source()) rx.release(freed);
      return true;
    }
    if (e.stage!=File) {
      if (f.kind!=Start || f.block.size!=Chunk || f.block.bytes[0]!=uint8_t(e.stage) ||
          f.seq!=period*PeriodMs+e.start) return false;
    } else if (f.kind==Data) {
      if (!rx.accept(f.seq,f.block,m.length,[&](const Block& b) {
        if (!sink()) return tx.push(b);
        if (!m.stream && m.length>MaxBytes && !external) return false;
        if (!stored.seen(b.index)) {
          if (b.index<stored.base || b.index-stored.base>=32) return false;
          unsigned at=b.index*Chunk;
          if (m.stream) {
            if (at<retired || at-retired+b.size>ringSize) return false;
            unsigned start=at%ringSize, first=std::min<unsigned>(b.size,ringSize-start);
            memcpy(buffer()+start,b.bytes,first);
            memcpy(buffer(),b.bytes+first,b.size-first);
          } else memcpy(buffer()+at,b.bytes,b.size);
          stored.mark(b.index);
        }
        rx.release(1);
        if (bytes()==m.length && !verified) {
          verified=verify(buffer(),m.length,m.digest);
          if (!verified) failed=true;
        }
        return !failed;
      })) return false;
    } else if (f.kind!=Poll) return false;
    ackSeq=f.seq; ackDue=true;
    return true;
  }
  void finish(const Event& e) {
    if (!e.involved(m.pos) || !e.reply) return;
    if (e.to==m.pos && sent) {
      retrans+=tx.expire(Time(period*PeriodMs+e.end)*1000);
      sent=false;
    }
    ackDue=false;
  }
};
} }
