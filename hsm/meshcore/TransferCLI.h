#pragma once
#include "../radio/Transport.h"
#include "Config.h"
#include <new>
#include <stdlib.h>
#ifdef HSM_REPEATER
#include "LastHop.h"
#endif
#ifdef NRF52_PLATFORM
#include <nrf_soc.h>
#include <nrf_sdm.h>
#endif

namespace hsm { namespace live {
inline bool randomChallenge(uint8_t* out) {
#ifdef ESP32
  esp_fill_random(out,16);
  return true;
#else
  uint8_t enabled=0;
  if (sd_softdevice_is_enabled(&enabled)!=0) return false;
  if (enabled) {
#ifdef HSM_FILE_SOURCE
    // BLE and HSM share the SoftDevice pool. Allow replenishment between keys.
    uint32_t start=millis();
    do {
      if (!sd_rand_application_vector_get(out,16)) return true;
      delay(2);
    } while (millis()-start<150);
    return false;
#else
    return sd_rand_application_vector_get(out,16)==0;
#endif
  }
  NRF_RNG->EVENTS_VALRDY=0; NRF_RNG->TASKS_START=1;
  unsigned count=0; uint32_t start=millis();
  while (count<16 && millis()-start<100) {
    if (NRF_RNG->EVENTS_VALRDY) {
      out[count++]=NRF_RNG->VALUE;
      NRF_RNG->EVENTS_VALRDY=0;
    }
  }
  NRF_RNG->TASKS_STOP=1;
  return count==16;
#endif
}
inline void hex(char* out,const uint8_t* bytes,unsigned n) {
  const char* digits="0123456789abcdef";
  while (n--) { *out++=digits[*bytes>>4]; *out++=digits[*bytes++&15]; }
  *out=0;
}
inline bool parseHex(const char* in,uint8_t* out,unsigned n) {
  if (!n || strlen(in)!=n*2) return false;
  for (unsigned i=0;i<2*n;i++) {
    char c=in[i];
    if (c>='0' && c<='9') c-='0';
    else if (c>='a' && c<='f') c=c-'a'+10;
    else return false;
    if (i&1) out[i/2]|=c; else out[i/2]=c<<4;
  }
  return true;
}
inline bool field(const char*& s,uint32_t& v,uint32_t limit) {
  return survey::number(s,v,limit) && *s++==' ';
}

// Internal sender API and authenticated admin commands on repeaters.
class TransferCLI {
  Node node;
#ifdef HSM_REPEATER
  LastHop ota;
#endif
  uint8_t* uploadBuffer=nullptr;
  void releaseBuffer() {
#ifdef HSM_FILE_SOURCE
    node.reader=nullptr; node.readAt=nullptr; node.cachedBytes=0;
#endif
    free(uploadBuffer); uploadBuffer=node.external=nullptr;
#ifdef HSM_REPEATER
    ota.finish(false);
#endif
  }
  Transport rf;
  uint8_t challenge[16]{};
  bool staging=false,hashed=false,running=false,ending=false,delivered=false;
  uint8_t keys=0;
  unsigned senderAllowance=300;
  unsigned uploaded=0, queue=0, serviceMs=0;
  bool dropped=false,tracking=false;
  uint32_t lastDrops=0;
  uint32_t prepared=0,started=0,deadline=0,epoch=0,homeAt=0,retry=0;
  const char* result="idle";
  struct Charge { uint32_t at=0,seconds=0; } ledger[24];
  // A temporary offer is read-only. Only a specific authenticated flowtmp
  // plan can use the full-hour ceiling, and only fire books the first grant.
  // Never write a temporary ceiling into Settings or the sender defaults.
  enum class Plan { Object, Segment, Continuous, Temporary };
  bool temporary=false;
  uint8_t requester[32]{};
  // Adjacent renewals share one rolling ledger slot, including after release.
  int activeCharge=-1;
  unsigned renewedAt=0,extensions=0;
  bool allowsContinuous(const survey::Settings* cfg) const {
    return cfg ? cfg->maxHour==3600 && cfg->maxUser==3600 : senderAllowance==3600;
  }
  void extend(uint32_t now) {
    if (!node.m.continuous || activeCharge<0 || !rf.locked || !node.active() ||
        node.complete || node.failed || node.progress<=renewedAt || node.period-node.changed>3 ||
        int32_t(deadline-now)>20000 || survey::due(now,deadline)) return;
    // Only committed, target-acknowledged progress can buy another grant.
    // Neither queued bytes nor HSM retransmissions move this watermark.
    renewedAt=node.progress;
    ++extensions;
    deadline+=1000u*node.m.seconds;
    auto& c=ledger[activeCharge];
    c.at=deadline; c.seconds=std::min<uint32_t>(3600u,c.seconds+node.m.seconds);
  }
  uint32_t ended=0,cooldown=0;
  bool cooled=true;
  void wipe() {
    for (auto& l:rf.adjacent) l.clearKey();
    ::clean(challenge,sizeof(challenge));
    releaseBuffer();
    temporary=false; activeCharge=-1; ::clean(requester,sizeof(requester));
    staging=hashed=false; keys=0; uploaded=0;
  }
  bool fund(uint32_t now,const survey::Settings* cfg,unsigned seconds,bool temp,const uint32_t* start=nullptr) {
    unsigned total=0;
    Charge* avail=nullptr;
    for (auto& c:ledger) {
      if (int32_t(now-c.at)>=3600000) c.seconds=0;
      if (!c.seconds) avail=&c;
      total+=c.seconds;
    }
    if (!cooled && now-ended>=cooldown) cooled=true;
    unsigned limit=temp ? 3600u : cfg ? std::min(cfg->maxHour,cfg->maxUser) : senderAllowance;
    if (!cooled || !avail || total+seconds>limit) return false;
    if (!start) return true;
    activeCharge=int(avail-ledger); renewedAt=extensions=0;
    avail->at=*start+1000u*seconds; avail->seconds=seconds;
    cooldown=(cfg ? cfg->cooldown : 60)*1000;
    return true;
  }
  bool permitted(const survey::Settings* cfg,bool temp) const {
    auto& m=node.m;
    if (!m.valid() || (m.continuous && !temp && !allowsContinuous(cfg)) || (cfg && (!cfg->enabled || !cfg->password || m.seconds>cfg->maxSession ||
        m.floor<(cfg->critical ? std::max(cfg->minimum,cfg->criticalMin) : cfg->minimum)))) return false;
    for (unsigned i=0;i<m.mode;i++) {
      if (!survey::allowed(m.hz[i]) || (cfg && !cfg->contains(m.hz[i])) ||
          fabs(double(m.hz[i])-double(radio.freqMHz)*1000000.0)<500000.0) return false;
      for (unsigned j=0;j<i;j++)
        if (fabs(double(m.hz[i])-double(m.hz[j]))<500000.0) return false;
    }
    return true;
  }
  bool plan(const char* s,const survey::Settings* cfg,uint32_t now,Plan kind,const uint8_t* admin) {
    bool temp=kind==Plan::Temporary;
    uint32_t v[10];
    const uint32_t bounds[]={UINT32_MAX,MaxHops,MaxHops,3,1,MaxImage,3600,UINT32_MAX,UINT32_MAX,UINT32_MAX};
    for (unsigned i=0;i<9;i++) if (!field(s,v[i],bounds[i])) return false;
    if (!survey::number(s,v[9],bounds[9]) || *s) return false;
    Manifest m;
    m.id=v[0]; m.pos=v[1]; m.hops=v[2]; m.mode=v[3]; m.reverse=v[4];
    m.stream=kind!=Plan::Object;
    m.continuous=temp || kind==Plan::Continuous;
    if (m.stream && m.reverse) return false;
    if (temp && (cfg ? !admin || !m.pos : m.pos!=0)) return false;
    m.length=v[5]; m.seconds=v[6]; memcpy(m.hz,v+7,sizeof(m.hz));
    m.floor=cfg ? (cfg->critical ? std::max(cfg->minimum,cfg->criticalMin) : cfg->minimum) : 1;
    wipe(); delivered=false;
    node.~Node(); new (&node) Node();
    rf.~Transport(); new (&rf) Transport();
    node.begin(m);
    if (!permitted(cfg,temp) || (temp && !fund(now,cfg,m.seconds,true)) || !randomChallenge(challenge)) return false;
    if (m.length>MaxBytes && m.pos==m.source()) {
#if defined(HSM_FILE_SOURCE)
      if (!m.stream) return false;
#elif defined(Vision_Master_E290) || defined(HSM_V4_OTA)
      uploadBuffer=static_cast<uint8_t*>(ps_malloc(m.length));
      if (!uploadBuffer) return false;
      node.external=uploadBuffer;
#else
      return false;
#endif
    }
#if defined(Vision_Master_E290) && defined(HSM_REPEATER) && !defined(HSM_TEST_SMALL_RING)
    if (m.continuous && m.pos==m.sink()) {
      uploadBuffer=static_cast<uint8_t*>(ps_malloc(LargeRing));
      if (uploadBuffer) { node.external=uploadBuffer; node.ringSize=LargeRing; }
      // An allocation failure leaves the original SRAM ring in use.
    }
#endif
    temporary=temp;
    if (temp && admin) memcpy(requester,admin,sizeof(requester));
    prepared=now; staging=true; result="staged";
    return true;
  }
  bool key(const char* s) {
    uint32_t side;
    if (!hashed || !field(s,side,1) || strlen(s)!=97 || s[32]!=' ' ||
        (keys&(1u<<side)) || (side ? node.m.pos==node.m.hops : !node.m.pos)) return false;
    uint8_t peer[16], secret[32];
    char nonce[33]; memcpy(nonce,s,32); nonce[32]=0;
    bool ok=parseHex(nonce,peer,16) && memcmp(peer,challenge,16) && parseHex(s+33,secret,32);
    if (ok) {
      rf.adjacent[side].provision(node.m,side,secret,challenge,peer);
      keys|=1u<<side;
    }
    ::clean(secret,sizeof(secret));
    return ok;
  }
  void end(const char* why) { result=why; ending=true; }
public:
  void senderLimit(unsigned seconds) { senderAllowance=std::max(300u,std::min(3600u,seconds)); }
  template<class Image> bool load(Image& file,uint32_t offset,char* sha) {
    if (!staging || node.m.pos!=node.m.source()) return false;
#ifdef HSM_FILE_SOURCE
    if (node.m.length>MaxBytes) {
      SHA256 hash;
      for (unsigned at=0;at<node.m.length;) {
        unsigned n=std::min<unsigned>(MaxBytes,node.m.length-at);
        if (!file.read(offset+at,node.object,n)) return false;
        hash.update(node.object,n); at+=n;
      }
      hash.finalize(node.fileDigest,32);
      hex(sha,node.fileDigest,32);
      node.reader=&file; node.fileBase=offset; node.cachedBytes=0;
      node.readAt=[](void* ptr,uint32_t at,uint8_t* dest,unsigned n)->bool {
        return static_cast<Image*>(ptr)->read(at,dest,n);
      };
      uploaded=node.m.length;
      return true;
    }
#endif
    if (!file.read(offset,node.buffer(),node.m.length)) return false;
    SHA256 hash; uint8_t bytes[32];
    hash.update(node.buffer(),node.m.length); hash.finalize(bytes,sizeof(bytes));
    hex(sha,bytes,32);
    uploaded=node.m.length;
    return true;
  }
  bool sentData() const { return node.dataSent!=0; }
  bool temporaryActive() const { return running && temporary; }
  unsigned renewals() const { return extensions; }
  unsigned progress() const { return node.progress; }
#ifdef HSM_OTA_CONTROLLER
  unsigned linkPeriod() const { return node.period; }
  unsigned linkLevel() const { return node.tx.speed.level; }
  unsigned linkRetries() const { return node.retrans; }
  int linkRSSI() const { return rf.rssi; }
  int linkSNR() const { return rf.snr; }
#endif
  bool finished() const { return !running && !strcmp(result,"done"); }
  bool busy() const { return running; }
  bool held() const { return rf.detached; }
  void status(char* out) const {
    snprintf(out,140,"HSM %s id=%lu pos=%u mode=%u p=%u ext=%u bytes=%u/%u L=%u retry=%u q=%u svc=%u/%u ms=%u bad=%u miss=%u",
        result,(unsigned long)node.m.id,unsigned(node.m.pos),unsigned(node.m.mode),node.period,extensions,
        node.progress,unsigned(node.m.length),unsigned(node.tx.speed.level),node.retrans,node.tx.size(),
        unsigned(node.m.floor),node.timeline.service,serviceMs,rf.bad,rf.missed);
  }
  bool command(const char* p,char* out,Ownership& owner,const uint8_t* pub,
               const survey::Settings* cfg,bool blocked,const uint8_t* admin=nullptr) {
    if (strncmp(p,"hsm ",4)) return false;
    p+=4;
    uint32_t now=millis(),off=0;
    strcpy(out,"ERR hsm");
#ifdef HSM_REPEATER
    if (!strcmp(p,"ota")) { ota.status(out); return true; }
    if (!running && !strcmp(p,"discard")) {
      ota.discard(); wipe(); strcpy(out,"OK"); return true;
    }
#endif
    if (!strcmp(p,"clock")) { snprintf(out,48,"OK %lu",(unsigned long)now); return true; }
    if (!strcmp(p,"stats")) {
      auto& s=node.tx.speed;
      snprintf(out,140,"LINK L=%u target=%u pending=%u clean=%u retry=%u txms=%u RSSI=%d SNR=%d offset=%d peak=%u limit=%u",
        unsigned(s.level),unsigned(s.target),unsigned(s.pending),unsigned(s.clean),unsigned(s.retries),
        rf.txMs,rf.rssi,rf.snr,rf.offset,node.tx.peak,node.limiting);
      return true;
    }
    if (!strcmp(p,"state")) { status(out); return true; }
    if (!strcmp(p,"id")) { strcpy(out,"ID "); hex(out+3,pub,32); return true; }
    if (!strcmp(p,"cancel")) {
      if (running) end("cancelled");
      else { wipe(); result="idle"; delivered=false; ::clean(node.object,sizeof(node.object)); }
      strcpy(out,"OK"); return true;
    }
    if (running || blocked) { strcpy(out,"ERR busy"); return true; }
    if (staging && now-prepared>=1800000) { wipe(); result="expired"; }
    if (temporary && cfg && (!admin || memcmp(admin,requester,sizeof(requester)))) {
      strcpy(out,"ERR different HSM owner"); return true;
    }
    if (!strncmp(p,"budget ",7)) {
      p+=7;
      if (!strncmp(p,"temporary ",10)) {
        // Stateless counteroffer. A failed path or a lost reply holds
        // nothing. Use the existing cooldown, ledger and per-lease limit.
        p+=10;
        if ((cfg && (!admin || !cfg->enabled || !cfg->password)) ||
            !survey::number(p,off,3600) || *p || off<60) {
          strcpy(out,"ERR temporary allowance unavailable"); return true;
        }
        if (cfg) off=std::min<uint32_t>(off,cfg->maxSession);
        if (off<60) strcpy(out,"ERR HSM maximum lease below 60 s");
        else if (!fund(now,cfg,off,true)) strcpy(out,"OK wait");
        else snprintf(out,48,"OK temporary %u",unsigned(off));
        return true;
      }
      bool full=!strncmp(p,"continuous ",11);
      if (full) {
        if (!allowsContinuous(cfg)) {
          strcpy(out,"ERR continuous requires maxhour and maxuser 3600"); return true;
        }
        p+=11;
      }
      unsigned limit=cfg ? std::min(cfg->maxSession,std::min(cfg->maxHour,cfg->maxUser)) : senderAllowance;
      if (!survey::number(p,off,limit) || *p || off<(full ? 60u : 30u) || (cfg && (!cfg->enabled || !cfg->password)))
        strcpy(out,"ERR lease exceeds site policy or HSM disabled");
      else strcpy(out,fund(now,cfg,off,false) ? "OK ready" : "OK wait");
      return true;
    }
    const char* args=nullptr;
    Plan kind=Plan::Object;
    if (!strncmp(p,"flowtmp ",8)) { args=p+8; kind=Plan::Temporary; }
    else if (!strncmp(p,"flow ",5)) { args=p+5; kind=Plan::Continuous; }
    else if (!strncmp(p,"stream ",7)) { args=p+7; kind=Plan::Segment; }
    else if (!strncmp(p,"plan ",5)) args=p+5;
    if (args) {
      if (plan(args,cfg,now,kind,admin)) { strcpy(out,"READY "); hex(out+6,challenge,16); }
      else strcpy(out,"ERR plan, policy or entropy");
      return true;
    }
    if (!strncmp(p,"read ",5) && delivered && node.verified) {
      p+=5;
      if (survey::number(p,off,node.m.length-1) && !*p) {
        strcpy(out,"DATA "); hex(out+5,node.object+off,std::min<unsigned>(48,node.m.length-off));
      }
      return true;
    }
    if (!staging) return true;
#ifdef HSM_REPEATER
    if (node.m.stream && node.m.pos==node.m.sink() && hashed && cfg && permitted(cfg,temporary)) {
      if (!strncmp(p,"append ",7)) {
        p+=7; lora_sender::ImageInfo image{};
        if (field(p,off,MaxImage) && field(p,image.size,MaxImage) &&
            field(p,image.board,UINT32_MAX) && parseHex(p,image.sha,32) &&
            ota.append(node,off,image)) strcpy(out,"OK");
        else strcpy(out,"ERR stream offset, board or image");
        return true;
      }
      if (!strncmp(p,"ota ",4)) {
        p+=4; lora_sender::Session session{};
        bool ok=field(p,off,UINT32_MAX) && lora_sender::parseSession(p,session) &&
                ota.arm(off,session);
        ::clean(&session,sizeof(session));
        strcpy(out,ok ? "OK OTA armed" : "ERR stream or session");
        return true;
      }
    }
#endif
    if (!strncmp(p,"digest ",7) && !hashed) {
      uint8_t digest[32];
      if (parseHex(p+7,digest,32)) {
        memcpy(node.m.digest,digest,32); hashed=true; strcpy(out,"OK");
      }
    } else if (!strncmp(p,"key ",4) && key(p+4)) strcpy(out,"OK");
    else if (!strncmp(p,"put ",4) && node.m.pos==node.m.source()) {
      p+=4;
      if (node.m.length>MaxBytes && !node.external) return true;
      if (!field(p,off,node.m.length) || off!=uploaded) return true;
      unsigned n=strlen(p)/2;
      if (n<=48 && off+n<=node.m.length && parseHex(p,node.buffer()+off,n)) {
        uploaded+=n; prepared=now; strcpy(out,"OK");
      }
    } else if (!strcmp(p,"start") || !strncmp(p,"fire ",5)) {
      uint32_t at=now+(node.m.pos ? 250 : 1200);
      if (*p=='f') {
        p+=5;
        if (!survey::number(p,at,UINT32_MAX) || *p || int32_t(at-now)<500 || at-now>900000) return true;
      }
      auto& m=node.m;
      if (!hashed || !permitted(cfg,temporary) || keys!=((m.pos?1:0)|(m.pos<m.hops?2:0))) return true;
      if (m.pos==m.sink()) {
        if (m.stream) {
#ifdef HSM_REPEATER
          if (!ota.armed()) return true;
#else
          return true;
#endif
        } else if (m.length>MaxBytes && !node.external) return true;
      }
      if (m.pos==m.source() && (uploaded!=m.length ||
#ifdef HSM_FILE_SOURCE
          (node.reader ? memcmp(node.fileDigest,m.digest,32)!=0 :
           (m.length>MaxBytes || !verifyObject(node.buffer(),m.length,m.digest)))
#else
          !verifyObject(node.buffer(),m.length,m.digest)
#endif
          )) {
        strcpy(out,"ERR digest"); return true;
      }
      if (!owner.reserve()) return true;
      if (!fund(now,cfg,m.seconds,temporary,&at)) { owner.cancel(); strcpy(out,"ERR budget or cooldown"); return true; }
      started=epoch=at; deadline=epoch+1000u*m.seconds;
      if (!owner.arm(now,epoch-Margin,epoch+8)) { owner.cancel(); wipe(); return true; }
      ending=delivered=staging=false; running=true; homeAt=0; retry=now;
      queue=serviceMs=0; dropped=tracking=false;
      result="armed"; strcpy(out,"OK");
    }
    return true;
  }
  void tick(Ownership& owner,bool tx,bool safe,unsigned pending,unsigned free,uint32_t drops=0) {
    uint32_t now=millis();
#ifdef HSM_REPEATER
    if (!running) ota.expire(now);
#endif
    if (!running) {
      if (staging && now-prepared>=1800000) { wipe(); result="expired"; }
      return;
    }
    if (!ending && (!safe || survey::due(now,deadline))) end(safe ? "lease" : "revoked");
    if (!ending && !rf.detached) {
      unsigned used=100*pending/std::max(1u,free+pending);
      queue=std::max(queue,used);
      dropped|=!free || (tracking && drops!=lastDrops);
      tracking=true; lastDrops=drops;
      if (int32_t(now-(epoch-Margin))<0) return;
      if (int32_t(now-epoch)>=8) end("handoff");
      else if (tx || !radio_driver.hsmIdle() || !owner.claim(now,tx,false,false)) return;
      else if (!radio_driver.hsmDetach()) { owner.restored(); end("busy"); }
      else {
        if (homeAt) {
          serviceMs=now-homeAt;
          if (serviceMs<node.timeline.service*1000 || !node.nextPeriod(queue,dropped)) end("overload");
        }
        queue=0; dropped=false; homeAt=0;
        if (!ending && !rf.enter(node,epoch)) end("tune");
        if (!ending) result="active";
      }
    }
    if (!ending && rf.detached) {
      if (!rf.tick(node,now)) end("link");
#ifdef HSM_REPEATER
      else if (!ota.tick(rf.directRemaining(millis()))) end("ota");
#endif
      else if (!rf.locked && int32_t(now-started)>24000) end("acquisition");
      else if (rf.locked && int32_t(now-rf.epoch)>=int32_t(node.timeline.controlEnd(node.m,node.period)) &&
               node.complete && node.active()) end("done");
      else {
        extend(now);
        if (!rf.locked || int32_t(now-rf.epoch)<int32_t(node.timeline.close())) return;
      }
    }
    if (!survey::due(now,retry)) return;
    if (!rf.restore()) { end("restore"); retry=now+500; return; }
    owner.restored();
    if (!ending) {
      epoch=rf.epoch+PeriodMs;
      homeAt=millis();
      if (owner.arm(homeAt,epoch-Margin,epoch+8)) return;
      end("service");
    }
    delivered=node.verified && !strcmp(result,"done");
#ifdef HSM_REPEATER
    if (ota.attached()) {
      ota.finish(delivered);
      delivered=false;
      ::clean(node.object,sizeof(node.object));
    }
#endif
    owner.cancel(); wipe(); running=false;
    ended=millis(); cooled=false;
  }
};
} }
