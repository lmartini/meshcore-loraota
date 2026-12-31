#pragma once
#include "../core/Frequency.h"
#include <stdio.h>
#include <string.h>

namespace hsm {
namespace survey {

inline bool due(uint32_t now, uint32_t deadline) {
  return int32_t(now-deadline)>=0;
}
inline bool allowed(uint32_t hz) {
  return hz>=HSM_MIN_CENTER_HZ && hz<=HSM_MAX_CENTER_HZ;
}
inline bool digit(char c) { return c>='0' && c<='9'; }
inline bool number(const char*& p, uint32_t& n, uint32_t maximum) {
  n=0;
  if (!digit(*p)) return false;
  while (digit(*p)) {
    unsigned v=*p++-'0';
    if (v>maximum || n>(maximum-v)/10) return false;
    n=n*10+v;
  }
  return true;
}
// Parse decimal MHz without passing through a float. The caller checks separators.
inline bool mhz(const char*& p, uint32_t& hz) {
  if (!number(p,hz,4000)) return false;
  hz*=1000000;
  if (*p=='.') {
    ++p;
    if (!digit(*p)) return false;
    for (uint32_t scale=100000;scale && digit(*p);scale/=10)
      hz+=(*p++-'0')*scale;
    if (digit(*p)) return false;
  }
  return hz!=0;
}
inline void frequency(char (&out)[16],uint32_t hz) {
  snprintf(out,sizeof(out),"%lu.%06lu",(unsigned long)(hz/1000000),(unsigned long)(hz%1000000));
  for (size_t n=strlen(out);n>7 && out[n-1]=='0';--n) out[n-1]=0;
}
struct Grid {
  uint32_t start=0, step=0, count=0;
  uint32_t at(unsigned i) const { return start+i*step; }
  bool parse(const char* p) {
    uint32_t lo,hi,delta;
    if (!mhz(p,lo) || *p++!=' ' || !mhz(p,hi) || *p++!=' ' ||
        !mhz(p,delta) || *p || !allowed(lo) || !allowed(hi) ||
        hi<lo || (hi-lo)%delta || (hi-lo)/delta>=Channels) return false;
    start=lo; step=delta; count=(hi-lo)/delta+1;
    return true;
  }
  bool valid() const {
    return count==0 || (count<=Channels && allowed(start) && step &&
           uint64_t(start)+uint64_t(count-1)*step<=HSM_MAX_CENTER_HZ);
  }
};
struct Settings {
  uint32_t pool[Channels]{}, count=0, revision=0;
  Grid range;
  uint8_t verifier[32]{};
  uint32_t login=3600, maxSession=180, maxHour=600, maxUser=300, cooldown=60;
  uint8_t enabled=0, automatic=0, background=0, gfsk=0;
  uint8_t critical=0, minimum=1, criticalMin=3, password=0;
  bool contains(uint32_t hz) const {
    for (unsigned i=0;i<count;++i) if (pool[i]==hz) return true;
    return false;
  }
  bool valid(uint32_t meshHz=0) const {
    if (count>Channels || !range.valid() || enabled>1 || automatic>1 || background>1 ||
        gfsk>1 || critical>1 || password>1 || (enabled && !password) ||
        minimum<1 || minimum>5 || criticalMin<1 || criticalMin>5 ||
        !maxSession || !maxHour || !maxUser || maxSession>3600 || maxHour>3600 ||
        maxUser>3600 || cooldown>86400 || login>86400) return false;
    for (unsigned i=0;i<count;++i) {
      // MeshCore stores MHz in a float. Compare at radio precision too.
      if (!allowed(pool[i]) || float(pool[i])/1000000.0f==float(meshHz)/1000000.0f ||
          (pool[i]>meshHz ? pool[i]-meshHz : meshHz-pool[i])<=64) return false;
      for (unsigned j=0;j<i;++j) if (float(pool[i])/1000000.0f==float(pool[j])/1000000.0f) return false;
    }
    return true;
  }
  bool list(const char* p) {
    count=0;
    if (!strcmp(p,"clear")) return true;
    while (count<Channels) {
      if (!mhz(p,pool[count])) return false;
      ++count;
      if (!*p) return true;
      if (*p++!=',') return false;
    }
    return false;
  }
};

// Two alternating, independently checked records. A failed write keeps the
// previous record intact. The filesystem adapter always truncates its target.
struct Record {
  uint32_t magic=0x48534d32, sequence=0;
  Settings settings;
  uint32_t check=0;
  uint32_t checksum() const {
    auto data=reinterpret_cast<const uint8_t*>(this);
    uint32_t x=2166136261u;
    for (size_t i=0;i<sizeof(*this)-sizeof(check);++i) x=(x^data[i])*16777619u;
    return x;
  }
  bool valid() const { return magic==0x48534d32 && check==checksum() && settings.valid(); }
};
struct Config {
  Settings cfg;
  uint32_t sequence=0;
  int slot=-1;
  template<class Storage> void load(Storage& io) {
    Record r;
    for (int i=0;i<2;++i) if (io.read(i,r) && r.valid() &&
        (slot<0 || int32_t(r.sequence-sequence)>0)) {
      cfg=r.settings; sequence=r.sequence; slot=i;
    }
  }
  template<class Storage> bool save(Storage& io,const Settings& proposed) {
    if (!proposed.valid()) return false;
    Record r,verify;
    r.settings=proposed; r.sequence=sequence+1; r.check=r.checksum();
    int dst=slot==0 ? 1 : 0;
    if (!io.write(dst,r) || !io.read(dst,verify) || !verify.valid() ||
        memcmp(&verify,&r,sizeof(r))) return false;
    cfg=proposed; sequence=r.sequence; slot=dst;
    return true;
  }
};
} // namespace survey
} // namespace hsm
