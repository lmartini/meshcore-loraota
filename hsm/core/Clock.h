#pragma once
#include "Frame.h"
#include <algorithm>

namespace hsm {
struct Calibration {
  int64_t theta[5]{}, delay[5]{};
  unsigned count=0;
  uint32_t last=0;
  bool sample(uint32_t id, uint32_t follow, bool verified, Time t1, Time t2,
              Time t3, Time t4, Time maxRoundTrip=2000) {
    if (!verified || count>=5 || id!=follow || id<=last || t3<t2 || t4<t1 ||
        t4-t1<t3-t2 || t4-t1-(t3-t2)>maxRoundTrip ||
        std::max(t4,t3)>Time(INT64_MAX/2)) return false;
    last=id;
    theta[count]=(int64_t(t2)-int64_t(t1)+int64_t(t3)-int64_t(t4))/2;
    delay[count++]=(t4-t1-(t3-t2))/2;
    return true;
  }
  bool estimate(int64_t& offset, uint32_t& path, unsigned tolerance) {
    if (count!=5) return false;
    std::sort(theta,theta+5);
    std::sort(delay,delay+5);
    if (theta[4]-theta[0]+delay[4]-delay[0]>tolerance) return false;
    offset=theta[2]; path=delay[2];
    return true;
  }
};

enum Lock { Acquiring, Tracking, Holdover, Silent };
struct Clock {
  Lock state=Acquiring;
  Time origin=0, lost=0, tick=0, master=0, lastSample=0;
  uint32_t serial=0, sequence=0, bound=0, path=0, ppm=40, hopError=40;
  int32_t trim=0, filtered=0, previous=0;
  unsigned good=0;

  void calibrate(Time local, int64_t offset, uint32_t propagation) {
    lastSample=tick=local; master=local-offset; path=propagation;
  }
  Time read(Time local) const {
    Time dt=local>=tick ? local-tick : 0;
    return master+dt+int64_t(dt)*trim/1000000;
  }
  // Apply only at a boundary. The conversion remains continuous, even for a
  // negative correction. DATA / ACK samples cannot refresh the master age.
  bool track(Time local, Time scheduledEnd, bool trustedParent, unsigned guard) {
    if (!trustedParent || local<tick || local<=lastSample) return false;
    int64_t residual=int64_t(read(local))-int64_t(scheduledEnd)-path;
    if (residual>guard || residual<-int64_t(guard)) return false;
    if (lastSample && local-lastSample>=10000) {
      int64_t slope=(residual-previous)*1000000/int64_t(local-lastSample);
      int64_t adjust=slope+(filtered+3*residual)/24;
      master=read(local); tick=local;
      trim=int32_t(std::max<int64_t>(-ppmLimit(),std::min<int64_t>(ppmLimit(),trim-adjust)));
    }
    previous=int32_t(residual);
    filtered=int32_t((filtered+residual)/2);
    lastSample=local;
    return true;
  }
  int64_t ppmLimit() const { return ppm; }
  Time age(Time now) const { return now>=origin ? now-origin : 0; }
  Time error(Time now) const {
    return bound+(age(now)*ppm+999999)/1000000;
  }
  void miss() {
    good=0;
    if (state==Tracking) state=Holdover;
  }
  void inhibit(Time now) {
    if (state!=Silent) { lost=now; state=Silent; good=0; }
  }
  bool timedOut(Time now) const { return state==Silent && now>=lost+10*Second; }
  bool permit(Time now, Time end, Time peerError, unsigned jitter, unsigned guard) {
    if (state==Acquiring || state==Silent) return false;
    if (end<now || age(end)>=10*Second || error(end)+peerError+jitter>=guard) {
      inhibit(now);
      return false;
    }
    return true;
  }
  // Caller verifies peer, AEAD, session and revision before dispatch.
  bool receive(const Frame& f, bool parent, uint32_t expectedSeq, uint32_t cycle,
               Time scheduled, Time local, unsigned guard) {
    const Reference& r=f.sync;
    if (!parent || f.kind!=Sync || f.seq!=expectedSeq || f.seq<=sequence ||
        r.end!=scheduled || r.cycle!=cycle || r.phase || !r.id || r.id<serial ||
        r.age>r.end || r.age>=10*Second || r.error+hopError>=guard ||
        timedOut(scheduled) || r.hold>1) return false;
    if (r.hold) {
      if (r.id!=serial || r.end-r.age>origin) return false;
      sequence=f.seq;
      miss();
      return true;
    }
    if (r.id==serial || (serial && r.end-r.age<=origin) ||
        !track(local,scheduled,true,guard)) return false;
    bool consecutive=sequence+1==f.seq;
    serial=r.id; sequence=f.seq; origin=r.end-r.age;
    // Parent already included drift through the relay. Add only future drift.
    Time inherited=Time(r.age)*ppm/1000000;
    bound=uint32_t(r.error+hopError-std::min<Time>(inherited,r.error));
    if (state==Silent && (!consecutive || !good)) { good=1; return true; }
    state=Tracking; good=0;
    return true;
  }
};
} // namespace hsm
