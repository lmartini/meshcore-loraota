#pragma once
#include "../radio/Survey.h"

namespace hsm {
namespace survey {
inline bool take(const char*& p,const char* word) {
  size_t n=strlen(word);
  if (strncmp(p,word,n) || (p[n] && p[n]!=' ')) return false;
  p+=n;
  while (*p==' ') ++p;
  return true;
}
inline bool page(const char* p,unsigned count,unsigned per,unsigned& start) {
  uint32_t v=1;
  if (*p && (!take(p,"page") || !number(p,v,Channels) || *p || !v)) return false;
  start=(v-1)*per;
  return start<count;
}
inline const char* flag(bool b) { return b ? "on" : "off"; }
inline bool toggle(const char* p,uint8_t& value) {
  if (!strcmp(p,"on")) value=1;
  else if (!strcmp(p,"off")) value=0;
  else return false;
  return true;
}
inline void db(char (&buf)[10],uint8_t half) {
  snprintf(buf,sizeof(buf),"-%u.%u",unsigned(half/2),half%2 ? 5u : 0u);
}

class Commands : public Scanner {
  void noise(const char* p,char* out) const {
    bool manual=manualCount()>0;
    if (take(p,"manual")) manual=true;
    else if (take(p,"background")) manual=false;
    unsigned n=manual ? manualCount() : backgroundCount();
    if (!n) { snprintf(out,140,"%s no results, skipped=%lu",status(),(unsigned long)skipped); return; }
    auto hz=[&](unsigned i){return manual ? manualHz(i) : backgroundHz(i);};
    if (digit(*p)) {
      uint32_t channel;
      if (!mhz(p,channel) || *p) return;
      for (unsigned i=0;i<n;++i) if (channel==hz(i)) {
        Noise r=reading(manual,i);
        if (!r.samples) { strcpy(out,"No samples"); return; }
        char f[16],a[10],b[10],c[10];
        frequency(f,channel); db(a,r.floor); db(b,r.median); db(c,r.p95);
        snprintf(out,140,"%s SF5/BW500 %s %s n=%u age=%us P10=%s P50=%s P95=%s dBm busy=%u%%",
          f,manual ? "manual" : r.status==1 ? "stale" : r.status==2 ? "short" : "fresh",
          cfg.contains(channel) ? "pool" : "RX-only",unsigned(r.samples),unsigned(r.age),a,b,c,unsigned(r.busy));
        return;
      }
      strcpy(out,"ERR outside grid"); return;
    }
    unsigned first;
    if (!page(p,n,3,first)) return;
    // Compact cached keys avoid sorting the 80 samples at every comparison.
    struct Rank { uint8_t i,p95,busy,status; };
    Rank rows[Channels];
    for (unsigned i=0;i<n;++i) {
      Noise r=reading(manual,i);
      rows[i]={uint8_t(i),r.p95,r.busy,r.status};
    }
    std::sort(rows,rows+n,[](const Rank& a,const Rank& b) {
      if (a.status!=b.status) return a.status<b.status;
      if (a.p95!=b.p95) return a.p95>b.p95;
      if (a.busy!=b.busy) return a.busy<b.busy;
      return a.i<b.i;
    });
    snprintf(out,140,"%s %s %u/%u P95 dBm,busy",status(),manual ? "manual" : "bg",first/3+1,(n+2)/3);
    for (unsigned j=first;j<n && j<first+3;++j) {
      Rank r=rows[j]; char f[16],v[10];
      frequency(f,hz(r.i)); db(v,r.p95);
      size_t used=strlen(out);
      snprintf(out+used,140-used,"\n%s%s %s,%u%%%s",f,cfg.contains(hz(r.i)) ? "" : "*",
        r.status==4 ? "?" : v,unsigned(r.busy),r.status==1 ? " stale" : r.status==2 ? " short" : "");
    }
  }
  void poolPage(const char* p,char* out) const {
    if (!cfg.count) { strcpy(out,"Pool empty"); return; }
    unsigned first;
    if (!page(p,cfg.count,8,first)) return;
    snprintf(out,140,"Pool %u/%lu",first/8+1,(unsigned long)((cfg.count+7)/8));
    for (unsigned j=first;j<cfg.count && j<first+8;++j) {
      char f[16]; frequency(f,cfg.pool[j]);
      size_t used=strlen(out); snprintf(out+used,140-used," %s",f);
    }
  }
  template<class IO> bool change(IO& io,const char* key,const char* p,Settings& s) {
    if (!strcmp(key,"noise.background")) return toggle(p,s.background);
    if (!strcmp(key,"noise.range")) {
      if (!strcmp(p,"clear")) { s.range=Grid(); return true; }
      return s.range.parse(p);
    }
    if (!strcmp(key,"hsm.password")) {
      if (strlen(p)>63) return false;
      memset(s.verifier,0,sizeof(s.verifier));
      s.password=*p!=0;
      if (s.password) io.verifier(p,s.verifier);
      else s.enabled=0;
      return true;
    }
    if (!strcmp(key,"hsm.enable")) return toggle(p,s.enabled);
    if (!strcmp(key,"hsm.auto")) return toggle(p,s.automatic);
    if (!strcmp(key,"hsm.gfsk")) return toggle(p,s.gfsk);
    if (!strcmp(key,"hsm.critical")) return toggle(p,s.critical);
    if (!strcmp(key,"hsm.freq")) return s.list(p);
    if (!strncmp(key,"hsm.freq",8) && strlen(key)==9) {
      unsigned i=key[8]=='+' ? s.count : unsigned(key[8]-'1');
      if ((i>2 && key[8]!='+') || i>s.count || i>=Channels || !mhz(p,s.pool[i]) || *p) return false;
      if (i==s.count) ++s.count;
      return true;
    }
    uint32_t v;
    if (!number(p,v,86400) || *p) return false;
    if (!strcmp(key,"hsm.login.timeout")) s.login=v;
    else if (!strcmp(key,"hsm.maxsession")) s.maxSession=v;
    else if (!strcmp(key,"hsm.maxhour")) s.maxHour=v;
    else if (!strcmp(key,"hsm.maxuser")) s.maxUser=v;
    else if (!strcmp(key,"hsm.cooldown")) s.cooldown=v;
    else if (!strcmp(key,"hsm.service.min") && v<=5) s.minimum=v;
    else if (!strcmp(key,"hsm.critical.min") && v<=5) s.criticalMin=v;
    else return false;
    return true;
  }
public:
  // out has at least 140 bytes, also with the three-byte CLI prefix.
  template<class IO> bool command(IO& io,const char* cmd,char* out,bool admin,
                                 const char* remoteText,bool blocked,bool queued,uint32_t meshHz) {
    const char* p=cmd;
    bool get=take(p,"get"),set=!get && take(p,"set"),scan=!get && !set && take(p,"scan");
    if ((!get && !set && !scan) ||
        (strncmp(p,"hsm",3) && strncmp(p,"noise",5))) {
      if (!owns()) return false;
      strcpy(out,"ERR radio in use, scan noise cancel"); return true;
    }
    if (!admin) { strcpy(out,"ERR admin only"); return true; }
    strcpy(out,"ERR invalid HSM or noise setting");
    if (scan && take(p,"noise")) {
      if (!strcmp(p,"cancel")) { stop(); strcpy(out,"OK cancel"); return true; }
      Grid g;
      if (!g.parse(p)) return true;
      if (busy() || blocked || queued || !io.available() || !io.healthy()) strcpy(out,"ERR busy or low battery");
      else request(g,io.now(),remoteText,out);
      return true;
    }
    if (get) {
      if (!strcmp(p,"hsm")) {
        snprintf(out,140,"HSM %s rev=%lu pool=%lu auto=%s gfsk=%s critical=%s service=%u/%u live=HSMv1 LoRa0-3",
          flag(cfg.enabled),(unsigned long)cfg.revision,(unsigned long)cfg.count,
          flag(cfg.automatic),flag(cfg.gfsk),flag(cfg.critical),unsigned(cfg.minimum),unsigned(cfg.criticalMin));
      } else if (!strcmp(p,"hsm.limits")) {
        snprintf(out,140,"login=%lu maxsession=%lu maxhour=%lu maxuser=%lu cooldown=%lu seconds",
          (unsigned long)cfg.login,(unsigned long)cfg.maxSession,(unsigned long)cfg.maxHour,
          (unsigned long)cfg.maxUser,(unsigned long)cfg.cooldown);
      } else if (!strcmp(p,"noise.status")) {
        snprintf(out,140,"%s bg=%s grid=%u manual=%u visits=%lu skip=%lu errors=%lu away=%lums",
          status(),flag(cfg.background),backgroundCount(),manualCount(),(unsigned long)visits,
          (unsigned long)skipped,(unsigned long)errors,(unsigned long)away);
      } else if (take(p,"noise")) noise(p,out);
      else if (take(p,"hsm.freq")) poolPage(p,out);
      return true;
    }
    if (!set) return true;
    if (busy() || blocked) {
      if (!strcmp(p,"hsm.enable off") || !strcmp(p,"noise.background off")) stop();
      else { strcpy(out,"ERR busy"); return true; }
    }
    char key[24];
    size_t n=strcspn(p," ");
    if (n>=sizeof(key)) return true;
    memcpy(key,p,n); key[n]=0; p+=n;
    while (*p==' ') ++p;
    Settings s=cfg;
    if (!change(io,key,p,s)) return true;
    if (s.enabled && !s.password) { strcpy(out,"ERR set hsm.password first"); return true; }
    bool pool=!strncmp(key,"hsm.freq",8);
    if (pool || !strcmp(key,"hsm.auto")) ++s.revision;
    if (!s.valid() || (pool && (!s.valid(meshHz) || !s.valid(io.home())))) return true;
    if (!save(io,s)) { strcpy(out,"ERR settings write"); return true; }
    if (pool || !strcmp(key,"noise.range")) clearHistory();
    strcpy(out,"OK");
    return true;
  }
};
} // namespace survey
} // namespace hsm
