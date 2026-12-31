#pragma once
#include "Schedule.h"
#include <functional>
#include "Frame.h"

namespace hsm {
constexpr unsigned Channels=51;
// Raw SX1262 half-dB units. Larger readings mean quieter channels.
struct Noise {
  uint8_t index=0, status=4, floor=0, median=0, p95=0, busy=0;
  uint16_t samples=0, age=65535;
  void write(uint8_t (&record)[10]) const {
    record[0]=index; record[1]=status; record[2]=floor; record[3]=median;
    record[4]=p95; record[5]=busy; put(record+6,samples,2); put(record+8,age,2);
  }
  bool read(const uint8_t (&record)[10]) {
    if (record[0]>=Channels || record[1]>4 || record[5]>100) return false;
    index=record[0]; status=record[1]; floor=record[2]; median=record[3];
    p95=record[4]; busy=record[5]; samples=get(record+6,2); age=get(record+8,2);
    return true;
  }
};
struct Survey {
  uint8_t raw[8][10]{};
  uint32_t stamp[8]{};
  unsigned visits=0;
  bool add(uint32_t seconds, const uint8_t (&data)[10]) {
    if (visits && seconds<=stamp[(visits-1)%8]) return false;
    unsigned i=visits++%8;
    stamp[i]=seconds;
    memcpy(raw[i],data,10);
    return true;
  }
  Noise summarize(uint32_t now) const {
    Noise r;
    uint8_t values[80];
    for (unsigned i=0; i<std::min(8u,visits); ++i) {
      if (stamp[i]>now || now-stamp[i]>7200) continue;
      r.age=std::min<uint32_t>(r.age,now-stamp[i]);
      memcpy(values+r.samples,raw[i],10);
      r.samples+=10;
    }
    unsigned n=r.samples;
    if (!n) return r;
    std::sort(values,values+n,std::greater<uint8_t>());
    r.floor=values[(n+9)/10-1];
    r.median=values[(n+1)/2-1];
    r.p95=values[(95*n+99)/100-1];
    unsigned busy=0;
    for (unsigned i=0; i<n; ++i) if (values[i]+12<r.floor) ++busy;
    r.busy=(busy*100+n/2)/n;
    r.status=n<40 ? 2 : r.age>1800 ? 1 : 0;
    return r;
  }
};

// Site masks and records are indexed by the controller's Hz list. The adapter
// verifies revisions, complete pages and permissions before setting these bits.
struct SitePool {
  uint64_t eligible=0;
  bool fixed=false;
  uint32_t ordered[3]{};
  Noise noise[Channels];
};
struct Selection {
  uint32_t hz[3]{};
  int worst=0;
  unsigned busy=0;
  bool found=false;
};
inline Selection select(const SitePool (&site)[Nodes], const uint32_t* hz, unsigned n,
                        Mode mode, uint32_t spacing, bool reverse=false) {
  Selection best;
  if (!hz || !n || n>Channels || (mode!=One && mode!=Three)) return best;
  uint64_t mask=(uint64_t(1)<<n)-1;
  for (unsigned i=0; i<n; ++i) {
    if (!hz[i]) return best;
    for (unsigned j=0; j<i; ++j) if (hz[i]==hz[j]) return best;
  }
  for (const auto& s:site) mask&=s.eligible;
  bool fresh=true;
  for (const auto& s:site)
    for (unsigned i=0; i<n; ++i)
      if ((mask>>i&1) && (s.noise[i].status || s.noise[i].age>1800 ||
                          s.noise[i].samples<40)) fresh=false;
  unsigned count=mode==Three ? n : 1;
  for (unsigned a=0; a<n; ++a) for (unsigned b=0; b<count; ++b)
    for (unsigned c=0; c<count; ++c) {
      unsigned ix[]={a,b,c};
      bool ok=true;
      for (unsigned j=0; j<unsigned(mode); ++j) {
        if (!(mask>>ix[j]&1)) ok=false;
        for (unsigned k=0; k<j; ++k) {
          uint32_t x=hz[ix[j]], y=hz[ix[k]];
          if (x==y || std::max(x,y)-std::min(x,y)<spacing) ok=false;
        }
        for (const auto& s:site) if (s.fixed && s.ordered[j]!=hz[ix[j]]) ok=false;
      }
      if (!ok) continue;
      int worst=255;
      unsigned busy=0;
      if (fresh) for (unsigned i=0; i<Links; ++i) {
        unsigned k=reverse ? Links-1-i : i;
        for (unsigned j=k; j<=k+1; ++j) {
          const Noise& r=site[j].noise[ix[i%unsigned(mode)]];
          worst=std::min<int>(worst,r.p95);
          busy=std::max<unsigned>(busy,r.busy);
        }
      }
      if (!best.found || worst>best.worst || (worst==best.worst && busy<best.busy)) {
        best.found=true; best.worst=worst; best.busy=busy;
        for (unsigned j=0; j<unsigned(mode); ++j) best.hz[j]=hz[ix[j]];
        if (!fresh) return best;
      }
    }
  return best;
}

// All masks come from completed tests on this assignment. The probe adapter
// checks RSSI, loss and SNR thresholds before setting a bit. Use a separate
// trial for fallback, since an HSM-3 test cannot qualify a common channel.
struct Trial {
  uint8_t forward[Links]{}, reverse[Links]{}, concurrent[Links]{};
  bool qualify(Mode mode, uint8_t (&levels)[Links]) const {
    if (mode!=One && mode!=Three) return false;
    uint8_t common[Links];
    for (unsigned i=0;i<Links;++i) {
      common[i]=forward[i]&reverse[i];
      if (mode==Three) common[i]&=concurrent[i];
      if (!(common[i]&1)) return false;
    }
    memcpy(levels,common,sizeof(common));
    return true;
  }
};
} // namespace hsm
