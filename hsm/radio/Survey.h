#pragma once
#include "../meshcore/Config.h"

namespace hsm {
namespace survey {

// Hardware runs in the repeater loop. Each tick takes at most one sample.
// During handoff the mesh retains every packet in its existing queues.
class Scanner : public Config {
  enum State { Idle, Reply, Waiting, Sampling, Restoring } state=Idle;
  uint32_t nextVisit=0, scheduled=0, limit=0, sampleAt=0, departed=0, dwell=0;
  uint32_t lastMs=0, seconds=0, fraction=0;
  uint32_t ticket=0;
  const void* response=nullptr;
  const char* responseText=nullptr;
  bool manual=false, cancel=false;
  uint8_t cursor=0, samples[100]{}, used=0;
  Survey history[Channels];
  Noise snapshots[Channels];
  uint32_t captured[Channels]{};
  Grid sweep;
  unsigned complete=0, index=0;
  const char* result="idle";

  void clock(uint32_t ms) {
    const uint32_t delta=ms-lastMs;
    lastMs=ms;
    seconds+=delta/1000;
    fraction+=delta%1000;
    seconds+=fraction/1000;
    fraction%=1000;
  }
  void record() {
    if (manual) {
      std::sort(samples,samples+100,std::greater<uint8_t>());
      Noise& r=snapshots[index];
      r.status=3; r.index=index; r.samples=100; r.age=0;
      r.floor=samples[9]; r.median=samples[49]; r.p95=samples[94]; r.busy=0;
      for (auto x:samples) if (x+12<r.floor) ++r.busy;
      captured[index]=seconds;
      complete=index+1;
    } else {
      uint8_t visit[10];
      memcpy(visit,samples,sizeof(visit));
      history[index].add(seconds,visit);
    }
  }
  void finish(const char* why) {
    state=Idle; result=why; response=nullptr; responseText=nullptr;
    cancel=false;
  }
  template<class IO> void release(IO& io,const char* why) {
    result=why;
    if (io.restore()) {
      away+=uint32_t(io.now()-departed);
      finish(why);
    } else {
      ++errors;
      state=Restoring;
      scheduled=io.now()+500;
    }
  }
  template<class IO> void tune(IO& io) {
    used=0;
    if (!io.tune(manual ? sweep.at(index) : backgroundHz(index))) {
      ++errors; release(io,"tune-error"); return;
    }
    dwell=io.now();
    sampleAt=dwell+3;
  }

public:
  uint32_t skipped=0, errors=0, visits=0;
  uint64_t away=0;
  void begin(uint32_t ms,unsigned jitter) {
    clock(ms); nextVisit=ms+9000+jitter%2001;
  }
  bool busy() const { return state!=Idle; }
  bool owns() const { return state==Sampling || state==Restoring; }
  bool waitingReply() const { return state==Reply; }
  const char* status() const {
    switch (state) {
      case Reply: return "await-tx";
      case Waiting: return "queued";
      case Sampling: return manual ? "sweep" : "visit";
      case Restoring: return "restore-error";
      default: return result;
    }
  }
  unsigned backgroundCount() const { return cfg.range.count ? cfg.range.count : cfg.count; }
  uint32_t backgroundHz(unsigned i) const { return cfg.range.count ? cfg.range.at(i) : cfg.pool[i]; }
  unsigned manualCount() const { return complete; }
  uint32_t manualHz(unsigned i) const { return sweep.at(i); }
  Noise reading(bool snapshot,unsigned i) const {
    if (!snapshot) {
      Noise r=history[i].summarize(seconds);
      r.index=i;
      return r;
    }
    Noise r=snapshots[i];
    r.age=std::min<uint32_t>(65535,seconds-captured[i]);
    return r;
  }
  void clearHistory() {
    for (auto& channel:history) channel=Survey();
    cursor=0;
  }
  void request(Grid grid,uint32_t ms,const char* remoteText,char* out) {
    sweep=grid; complete=0; manual=true; cancel=false;
    scheduled=ms+250;
    limit=ms+30000;
    state=remoteText ? Reply : Waiting;
    responseText=remoteText; response=nullptr;
    snprintf(out,140,"OK scan %lu channels ticket=%lu",(unsigned long)grid.count,
             (unsigned long)++ticket);
  }
  // Match the precise command buffer for both the reliable and legacy paths.
  void bind(const char* text,const void* packet) {
    if (state!=Reply || text!=responseText || response) return;
    if (!packet) { ++skipped; finish("reply-error"); }
    else response=packet;
  }
  void sent(const void* packet,bool ok,uint32_t ms) {
    if (state!=Reply || !response || packet!=response) return;
    if (!ok) { ++skipped; finish("reply-error"); return; }
    state=Waiting; scheduled=ms+300; response=nullptr; responseText=nullptr;
  }
  void stop() {
    if (state==Reply || state==Waiting) finish("cancelled");
    else if (state==Sampling) cancel=true;
  }
  template<class IO> void tick(IO& io,bool blocked,bool queued) {
    uint32_t ms=io.now();
    clock(ms);
    if (state==Restoring) {
      if (due(ms,scheduled)) release(io,"recovered");
      return;
    }
    if (state==Sampling) {
      if (cancel || blocked || queued) {
        ++skipped; release(io,cancel ? "cancelled" : "preempted"); return;
      }
      if (due(ms,limit) || ms-dwell>250) {
        ++errors; release(io,"timeout"); return;
      }
      if (!due(ms,sampleAt)) return;
      if (!io.sample(samples[used])) {
        ++errors; release(io,"read-error"); return;
      }
      sampleAt=io.now()+1;
      if (++used<(manual ? 100 : 10)) return;
      record();
      if (!manual) ++visits;
      if (manual && ++index<sweep.count) {
        if (!io.healthy()) { ++skipped; release(io,"low-battery"); }
        else tune(io);
      } else release(io,"done");
      return;
    }
    if (state!=Idle) {
      if (blocked || due(ms,limit)) { ++skipped; finish("expired"); return; }
      if (state==Reply || !due(ms,scheduled) || queued) return;
    } else {
      if (!cfg.background || !backgroundCount() || !due(ms,nextVisit)) return;
      nextVisit=ms+9000+io.jitter()%2001;
      if (blocked || queued) { ++skipped; return; }
      manual=false;
    }
    if (!io.healthy()) { ++skipped; finish("low-battery"); return; }
    departed=io.now();
    if (!io.acquire()) { ++skipped; finish("busy"); return; }
    state=Sampling;
    limit=departed+(manual ? 15000 : 250);
    index=manual ? 0 : cursor;
    if (!manual) cursor=(cursor+1)%backgroundCount();
    tune(io);
  }
};
} // namespace survey
} // namespace hsm
