#pragma once
#include "TransferCLI.h"

namespace hsm { namespace live {
// Use the existing full-key node discovery format. Discovery is a radio
// observation only. It never supplies a credential, contact or identity.
constexpr uint8_t RouteRepeater=2, RouteSensor=4;
constexpr int NoSignal=-128;
constexpr unsigned ListenMs=15000, MaxAge=3600;
inline void probeRequest(uint8_t* data,uint32_t tag,unsigned type) {
  data[0]=0x80;
  data[1]=(1u<<RouteRepeater)|(1u<<type);
  memcpy(data+2,&tag,4);
}
inline bool probeReply(const uint8_t* data,unsigned len,uint32_t tag) {
  return tag && len==38 && (data[0]==(0x90|RouteRepeater) || data[0]==(0x90|RouteSensor)) &&
         !memcmp(data+2,&tag,4);
}

class RouteProbe {
  uint8_t owner[32]{},target[32]{};
  uint32_t tag=0,started=0;
  unsigned type=0;
  int signal=NoSignal;
public:
  template<class Send>
  bool begin(const char* args,const uint8_t* admin,const survey::Settings& cfg,Send send) {
    uint32_t id,kind;
    if (!field(args,id,UINT32_MAX) || !id || !field(args,kind,RouteSensor) ||
        (kind!=RouteRepeater && kind!=RouteSensor) || strlen(args)<66 || args[64]!=' ') return false;
    char key[65]; memcpy(key,args,64); key[64]=0;
    uint8_t peer[32];
    if (!parseHex(key,peer,32)) return false;
    args+=65;
    // A pending provisioning operation may be surveying an unconfigured site.
    if (strcmp(args,"-")) {
      survey::Settings wanted;
      if (!cfg.enabled || !cfg.password || !wanted.list(args) || !wanted.count) return false;
      for (unsigned i=0;i<wanted.count;i++) if (!cfg.contains(wanted.pool[i])) return false;
    }
    if (tag && millis()-started<ListenMs) return false;
    uint8_t data[6]; probeRequest(data,id,kind);
    if (!send(data,sizeof(data))) return false;
    type=kind; signal=NoSignal; started=millis(); tag=id;
    memcpy(owner,admin,32); memcpy(target,peer,32);
    return true;
  }
  // Return true only for repeaters eligible for the normal neighbor table.
  bool observe(const uint8_t* data,unsigned len,int8_t inbound) {
    if (millis()-started>=ListenMs || !probeReply(data,len,tag)) return false;
    if ((data[0]&15)==type && !memcmp(data+6,target,32))
      signal=std::min<int>(inbound,int8_t(data[1]));
    return (data[0]&15)==RouteRepeater;
  }
  // Each admin reply fits reliable CLI even with two complete 32-byte
  // identities, SNR in quarter dB and age in minutes. Zero cursor ends it.
  template<class Rows>
  bool page(const char* args,const uint8_t* admin,const Rows& rows,unsigned count,
            uint32_t now,char* out) const {
    uint32_t id,i;
    if (!tag || millis()-started>=300000 || memcmp(admin,owner,32) ||
        !field(args,id,UINT32_MAX) || id!=tag || !survey::number(args,i,count) || *args ||
        count>255 || i>=count) return false;
    uint8_t page[70]{0,uint8_t(signal)};
    unsigned n=2;
    while (i<count && n<sizeof(page)) {
      const auto& row=rows[i++];
      uint32_t age=now-row.heard_timestamp;
      if (!row.heard_timestamp || age>MaxAge || row.snr==NoSignal) continue;
      memcpy(page+n,row.id.pub_key,32); n+=32;
      page[n++]=uint8_t(row.snr); page[n++]=uint8_t(age/60);
    }
    page[0]=i<count ? uint8_t(i) : 0;
    strcpy(out,"OK "); hex(out+3,page,n);
    return true;
  }
};
} }
