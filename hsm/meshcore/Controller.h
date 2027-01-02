#pragma once
#include "AutoRoute.h"
#include "../../examples/companion_radio/lora_ota/Sessions.h"

namespace hsm { namespace live {
// Runs on the companion. Only one ordinary MeshCore admin exchange is in
// flight at a time. Match both the full authenticated peer and reply tag.
class Controller {
  enum Step { Idle, Discover, Pick, Login, Password, Frequencies, MaxSession, MaxHour, MaxUser, Enable, Budget,
              PlanPath, Digest, Append, Right, Left, Clock, Fire, Sending,
              ReleasePath, TargetLogin, Arm, Handoff, Result };
  struct Peer : RouteContact {
    uint32_t delta=0, rtt=0;
  } peer[MaxHops+2];
  RouteContact targetNode;
  Path route, backup, retryRoute;
  bool manual=false, preview=false, planned=false, retryManual=false;
  bool (*persist)(const RouteSettings&)=nullptr;
  RouteSettings settings;
#ifdef HSM_FILE_SOURCE
  // The nRF52 loop has a 4 KiB stack. All mutation paths wipe this scratch copy.
  RouteSettings draft;
#endif
  AutoRoute* search=nullptr;
  void freeSearch() {
    if (search) { search->~AutoRoute(); free(search); search=nullptr; }
  }
  bool continuous=true;
  // Configured upper bound and the grant for this attempt are distinct.
  unsigned grant=180;
  unsigned count=0, pos=0, lease=180, allowance=0, part=8192, offset=0, length=0;
  uint32_t hz[3]{}, sid=0, sentAt=0, next=0, launch=0;
  unsigned mode=0, seq=0;
  char provision[64]{}, challenge[MaxHops+1][33]{}, secret[65]{};
  char sha[65]{}, whole[65]{}, tag[4]{}, answer[161]{}, message[105]="idle";
  bool waiting=false, ready=false;
  Step step=Idle;
  lora_sender::ImageReader* file=nullptr;
  lora_sender::ImageInfo info{};
  companion_ota::Pending arm{};
  companion_ota::Entry session{};
  // A failed stream can leave the target in its bootloader with no mesh
  // login. Keep only the last captured session, in RAM, for explicit retry.
  companion_ota::Entry recovery{};
  uint8_t recoverySHA[32]{};
  bool retrying=false;
  static bool number(const char* p,uint32_t& n,uint32_t max) {
    return survey::number(p,n,max) && !*p;
  }
  void transition(Step s,unsigned i,uint32_t delay=0) {
    step=s; pos=i; waiting=ready=false; next=millis()+delay;
  }
  // Exactly one alternate, and only while the selected image is untouched.
  // A failed admin/setup exchange precedes TargetLogin. After arming, only
  // a training failure with no transmitted DATA can reuse the target key.
  bool alternative(bool armed) {
    if (offset || !backup.count || !file || (armed && recovery.session.frequency!=hz[0])) return false;
    ::clean(secret,sizeof(secret)); ::clean(answer,sizeof(answer));
    route=backup; backup.count=0;
    if (armed) { retryRoute=route; retrying=true; }
    activate(); beginPart();
    return true;
  }
  void stop(const char* why) {
    freeSearch();
    if (step==Discover && preview) {
      snprintf(message,sizeof(message),"%.104s",why);
      transition(Idle,0); return;
    }
    if (!strcmp(why,"LoRaOTA complete")) {
      ::clean(&recovery,sizeof(recovery)); retryRoute.count=0;
      strcpy(message,why);
    }
    else snprintf(message,sizeof(message),"node %u step %u - %.73s",pos,unsigned(step),why);
    ::clean(secret,sizeof(secret)); ::clean(&session,sizeof(session));
    ::clean(answer,sizeof(answer)); arm.active=false;
    transition(Result,0);
  }
  void beginPart() {
    grant=lease;
    sid=controllerRandom(); if (!sid) { stop("Random source unavailable"); return; }
    length=continuous ? unsigned(info.size-offset) : std::min(part,unsigned(info.size-offset));
    if (length<info.size-offset) length-=length%lora_sender::CHUNK;
    transition(Budget,0);
  }
  // The command buffer is transient. Never write authentication material to logs.
  void request(char* out) {
    char freq[16]; survey::frequency(freq,hz[0]);
    switch (step) {
      case Login: case TargetLogin: strcpy(out,settings.password(peer[pos].id)); break;
      case Password: snprintf(out,160,"set hsm.password %s",provision); break;
      case Frequencies: snprintf(out,160,"set hsm.freq %s",settings.pool); break;
      case MaxSession: snprintf(out,160,"set hsm.maxsession %u",lease); break;
      case MaxHour: snprintf(out,160,"set hsm.maxhour %u",allowance); break;
      case MaxUser: snprintf(out,160,"set hsm.maxuser %u",allowance); break;
      case Enable: strcpy(out,"set hsm.enable on"); break;
      case Budget: snprintf(out,160,continuous ? "hsm budget temporary %u" : "hsm budget %u",grant); break;
      case PlanPath: snprintf(out,160,"hsm %s %u %u %u %u 0 %u %u %u %u %u",continuous ? "flowtmp" : "stream",
          unsigned(sid),pos,count,activeMode(),length,grant,unsigned(hz[0]),unsigned(hz[1]),unsigned(hz[2])); break;
      case Digest: snprintf(out,160,"hsm digest %s",sha); break;
      case Append: snprintf(out,160,"hsm append %u %u %u %s",offset,unsigned(info.size),unsigned(info.board),whole); break;
      case Right: {
        uint8_t k[32];
#ifdef MESHCORE_WIO_L1_OTA
        if (!randomChallenge(k) || !randomChallenge(k+16)) {
          ::clean(k,32); *out=0; return;
        }
#else
        esp_fill_random(k,32);
#endif
        hex(secret,k,32); ::clean(k,32);
        snprintf(out,160,"hsm key 1 %s %s",challenge[pos+1],secret); break;
      }
      case Left: snprintf(out,160,"hsm key 0 %s %s",challenge[pos-1],secret); break;
      case Clock: strcpy(out,"hsm clock"); break;
      case Fire: snprintf(out,160,"hsm fire %u",unsigned(launch+peer[pos].delta)); break;
      case ReleasePath: strcpy(out,"hsm state"); break;
      case Arm: snprintf(out,160,"start loraota %s 600",freq); break;
      case Handoff: {
        char key[33]; hex(key,session.session.key,16);
        snprintf(out,160,"hsm ota %u session %s %s",unsigned(sid),freq,key);
        ::clean(key,sizeof(key)); break;
      }
      default: *out=0;
    }
  }
  void accept(TransferCLI& local) {
    uint32_t now=millis(), n;
    const char* r=answer;
    if (!strncmp(r,"ERR",3)) {
      if (pos && step>=Login && step<=Left && alternative(false)) return;
      if (step==Password || step==Left || step==Right || step==Handoff || step==Arm)
        stop("Remote command rejected");
      else stop(r);
      return;
    }
    if (step!=Arm && step!=PlanPath && step!=ReleasePath &&
        strcmp(r,"OK") && strncmp(r,"OK ",3)) { stop("Command rejected"); return; }
    switch (step) {
      case Login:
        if (provision[0]) transition(Password,pos);
        else if (pos<count) transition(Login,pos+1);
        else transition(Budget,1);
        break;
      case Password: transition(Frequencies,pos); break;
      case Frequencies: transition(!continuous && allowance ? MaxSession : Enable,pos); break;
      case MaxSession: transition(MaxHour,pos); break;
      case MaxHour: transition(MaxUser,pos); break;
      case MaxUser: transition(Enable,pos); break;
      case Enable:
        if (pos<count) transition(Login,pos+1);
        else { ::clean(provision,sizeof(provision)); transition(Budget,1); }
        break;
      case Budget:
        // Check the local ledger before sending any more management
        // traffic. Refresh remote logins after a long budget wait.
        if (!strcmp(r,"OK wait")) { grant=lease; transition(Budget,0,60000); break; }
        if (continuous) {
          // Only a positive temporary offer is valid. A legacy OK is
          // insufficient. Every relay will check the final grant at staging.
          if (strncmp(r,"OK temporary ",13) || !number(r+13,n,grant) || n<60) {
            if (!pos || !alternative(false)) stop("Temporary allowance rejected");
            break;
          }
          grant=n;
        } else if (strcmp(r,"OK ready")) { stop("Budget rejected"); break; }
        if (!pos) transition(Login,1);
        else if (pos<count) transition(Budget,pos+1);
        else transition(PlanPath,0);
        break;
      case PlanPath: {
        uint8_t nonce[16];
        if (strncmp(r,"READY ",6) || !parseHex(r+6,nonce,16)) { stop("Plan rejected"); break; }
        strcpy(challenge[pos],r+6);
        if (!pos && !local.load(*file,offset,sha)) { stop("Local file read"); break; }
        if (!pos && continuous && strcmp(sha,whole)) { stop("Selected BIN changed"); break; }
        if (pos<count) transition(PlanPath,pos+1);
        else transition(Digest,0);
        break;
      }
      case Digest:
        if (pos<count) transition(Digest,pos+1);
        else transition(Append,count);
        break;
      case Append: transition(Right,0); break;
      case Right: transition(Left,pos+1); break;
      case Left:
        ::clean(secret,sizeof(secret));
        if (pos<count) transition(Right,pos);
        else if (offset) transition(Clock,1);
        else if (retrying) { session=recovery; transition(Handoff,count); }
        else transition(TargetLogin,count+1);
        break;
      case Clock:
        if (strncmp(r,"OK ",3) || !number(r+3,n,UINT32_MAX) || now-sentAt>18000) {
          stop("Clock reply too late"); break;
        }
        // Open RX before the controller. The first authenticated RF offer
        // supplies the precise epoch. No synchronized wall clocks required.
        peer[pos].delta=n-now-1500;
        peer[pos].rtt=now-sentAt;
        if (pos<count) transition(Clock,pos+1);
        else {
          launch=now+10000;
          for (unsigned i=1;i<=count;i++) launch+=5000+2*peer[i].rtt;
          transition(Fire,count);
        }
        break;
      case Fire:
        if (pos) transition(Fire,pos-1);
        else transition(Sending,0);
        break;
      case ReleasePath: {
        char expected[48]; snprintf(expected,sizeof(expected),"HSM done id=%u ",unsigned(sid));
        if (strncmp(r,expected,strlen(expected))) { stop("Incomplete release"); break; }
        if (pos<count) transition(ReleasePath,pos+1);
        else {
          offset+=length;
          if (offset==info.size) stop("LoRaOTA complete");
          else beginPart();
        }
        break;
      }
      case TargetLogin: transition(Arm,count+1); break;
      case Arm: {
        char line[166]; snprintf(line,sizeof(line),"%s%s",tag,r);
        if (!companion_ota::capture(arm,peer[pos].id,"HSM",line,now,session)) stop("Target arm failed");
        else {
          recovery=session; retryRoute=route; retryManual=manual; memcpy(recoverySHA,info.sha,32);
          transition(Handoff,count);
        }
        ::clean(line,sizeof(line)); break;
      }
      case Handoff:
        if (strcmp(r,"OK OTA armed")) { stop("Handoff not confirmed"); break; }
        ::clean(&session,sizeof(session)); transition(Clock,1); break;
      default: stop("Unexpected reply");
    }
    ::clean(answer,sizeof(answer));
  }
  void activate() {
    count=route.count;
    for (unsigned i=0;i<count;i++) static_cast<RouteContact&>(peer[i+1])=route.via[i];
    static_cast<RouteContact&>(peer[count+1])=targetNode;
    planned=true;
    if (preview) { transition(Idle,0); strcpy(message,"Route ready"); }
    else transition(Pick,0);
  }
  bool updateSettings(RouteSettings& proposed,char* out,bool write=true) {
    survey::Settings cfg;
    bool valid=proposed.valid(cfg);
    bool ok=valid && (!write || (persist && persist(proposed)));
    if (ok) {
      settings=proposed; mode=cfg.count; memcpy(hz,cfg.pool,sizeof(hz));
      planned=false; strcpy(message,"idle");
      strcpy(out,"OK");
    } else strcpy(out,valid ? "ERR HSM settings write" : "ERR invalid settings");
    ::clean(&proposed,sizeof(proposed));
    return ok;
  }
  template<class Contact,class Book>
  static bool resolve(const char*& p,Contact& found,Book& book,char* out) {
    bool quoted=*p=='"';
    if (quoted) ++p;
    const char* end=strchr(p,quoted ? '"' : ' ');
    if (!end && quoted) return false;
    if (!end) end=p+strlen(p);
    size_t len=end-p;
    if (!len || len>64) return false;
    char name[65]; memcpy(name,p,len); name[len]=0;
    p=end+unsigned(quoted);
    if (*p && *p!=' ') return false;
    while (*p==' ') ++p;
    uint8_t key[32];
    bool byKey=!quoted && len==64;
    if (byKey) {
      for (unsigned j=0;j<len;j++) if (name[j]>='A' && name[j]<='F') name[j]+=32;
      if (!parseHex(name,key,32)) return false;
    }
    bool match=false;
    for (int j=0;j<book.getTotalContactSlots();j++) {
      Contact c;
      if (!book.getContactByIdx(j,c)) continue;
      if (byKey ? memcmp(key,c.id.pub_key,32)!=0 :
          (len!=strnlen(c.name,sizeof(c.name)) || memcmp(name,c.name,len))) continue;
      if (match) { strcpy(out,"ERR ambiguous contact name"); return false; }
      found=c; match=true;
    }
    if (!match) strcpy(out,"ERR unknown contact name");
    return match;
  }
  void page(unsigned n,char* out) const {
    if (!planned || !n || n>(count+2)/2) { strcpy(out,"ERR no route page"); return; }
    snprintf(out,140,"%s HSM-%u %u/%u",manual ? "Manual" : "Auto",activeMode(),n,(count+2)/2);
    for (unsigned i=2*n-1;i<=count+1 && i<=2*n;i++) {
      auto& c=peer[i];
      int q=i>count ? route.finalQ : c.signal;
      char quality[18]="";
      if (q!=NoSignal) snprintf(quality,sizeof(quality)," %+.2fdB",q/4.0);
      size_t len=strlen(out);
      snprintf(out+len,140-len,"\n%u %s%.32s%s",i,i>count ? "OTA " : "",c.name,quality);
    }
  }
public:
  bool configure(bool (*save)(const RouteSettings&),RouteSettings& stored) {
    persist=save; char msg[64];
    bool ok=updateSettings(stored,msg,false);
    if (!ok) strcpy(message,"Invalid HSM settings. Check credentials and frequencies");
    return ok;
  }
  void observe(const uint8_t* data,unsigned len,int8_t q) {
    if (search) search->observe(data,len,q);
  }
  bool menuReady() const { return step==Idle && preview && planned; }
  bool discovering() const { return step==Discover; }
  const char* targetName() const { return targetNode.name; }
  const char* targetType() const { return targetNode.type==RouteSensor ? "Sensor" : "Repeater"; }
  unsigned activeMode() const { return mode==3 && count>=3 ? 3 : 1; }
  bool continuousMode() const { return continuous; }
  bool automatic() const { return !manual; }
  bool busy() const { return step!=Idle; }
  bool picking() const { return step==Pick; }
  bool result() const { return step==Result; }
  bool succeeded() const { return result() && !strcmp(message,"LoRaOTA complete"); }
  bool transferring() const { return step==Sending || step==Fire; }
  unsigned hops() const { return count; }
  const char* displayPhase() const {
    if (step==Sending) return nullptr;
    if (step==ReleasePath) return "Verifying";
    if (step==Fire) return "Starting links";
    if (step>=TargetLogin) return "Arming target";
    if (step==Budget) return "Checking budget";
    return "Setting up route";
  }
  unsigned imageSize() const { return info.size; }
  unsigned displayBytes(const TransferCLI& local) const {
    if (step==ReleasePath) return offset+length;
    return offset+(step==Sending ? std::min(length,local.progress()) : 0);
  }
  const uint8_t* destination() const { return targetNode.id; }
  void dismiss() { if (result()) { file=nullptr; transition(Idle,0); } }
  void select(lora_sender::ImageReader& reader,const lora_sender::ImageInfo& inspected) {
    if (!picking()) return;
    if (retrying && memcmp(recoverySHA,inspected.sha,32)) {
      stop("Retry requires the original BIN"); return;
    }
    file=&reader; info=inspected; hex(whole,info.sha,32); offset=0;
    seq=controllerRandom()%3844;
    beginPart();
  }
  void status(char* out,const TransferCLI& local) const {
    if (step==Idle && planned) {
      snprintf(out,130,"%s %s %.32s HSM-%u %u hops. hsm route page 1",
               manual ? "Manual" : "Auto",targetType(),targetName(),activeMode(),count);
      return;
    }
    if (step==Idle || step==Result) { snprintf(out,130,"%s",message); return; }
    if (step==Discover) {
      snprintf(out,130,"Discover %.32s via %.32s",targetName(),search->current()); return;
    }
    const char* stage=step==Idle ? "idle" : step==Pick ? "select file" :
      step==Budget ? "budget" : step==Sending ? "transfer" :
      step>=TargetLogin ? "LoRaOTA" : step>=ReleasePath ? "verify" : "setup";
    snprintf(out,130,"LoRaOTA %.32s %s hops=%u node=%u bytes=%u/%u",targetName(),stage,count,pos,
      offset+(step==Sending ? local.progress() : 0),unsigned(info.size));
  }
  // Resolve once while editing the route. All subsequent commands and
  // replies use the pinned 32-byte identity, never a prefix or display name.
  template<class Contact,class Book>
  bool command(const char* cmd,char* out,TransferCLI& local,Book& book) {
    if (strncmp(cmd,"hsm ",4)) return false;
    const char* p=cmd+4;
    if (!strcmp(p,"continuous")) {
      snprintf(out,100,"Continuous %s, lease %u s, grant %u s, renewals %u",
               continuous ? "on" : "off",lease,grant,local.renewals());
      return true;
    }
    if (!strcmp(p,"state")) { status(out,local); return true; }
    if (!strncmp(p,"route page ",11)) {
      uint32_t n;
      if (number(p+11,n,99)) page(n,out); else strcpy(out,"ERR route page");
      return true;
    }
    if (busy()) {
      if (!strcmp(p,"cancel") && !result()) { cancel(); strcpy(out,"OK"); }
      else strcpy(out,"ERR HSM busy");
      return true;
    }
    strcpy(out,"ERR HSM argument");
    if (!strcmp(p,"clear")) {
#ifdef HSM_FILE_SOURCE
      RouteSettings& blank=draft; blank.format=0x48535201;
#else
      RouteSettings blank;
#endif
      if (!updateSettings(blank,out)) return true;
      auto save=persist;
      this->~Controller(); ::clean(this,sizeof(*this)); new (this) Controller();
      persist=save;
    } else if (!strcmp(p,"continuous on") || !strcmp(p,"continuous off")) {
      continuous=!strcmp(p,"continuous on");
    } else if (!strcmp(p,"route clear")) {
      route.count=backup.count=count=0; manual=planned=false;
      strcpy(message,"idle");
    } else if (!strncmp(p,"admin list",10) && (!p[10] || p[10]==' ')) {
      uint32_t n=1;
      if (p[10] && (!number(p+11,n,99) || !n)) return true;
      unsigned pages=std::max(1u,(settings.used+1u)/2);
      if (n>pages) return true;
      snprintf(out,140,"Default %s. Overrides %u (%u/%u)",settings.common[0] ? "set" : "ACL",
               unsigned(settings.used),unsigned(n),pages);
      for (unsigned i=2*n-2;i<settings.used && i<2*n;i++) {
        const auto& e=settings.entries[i]; char name[33]{}; hex(name,e.id,4);
        Contact c;
        for (int j=0;j<book.getTotalContactSlots();j++)
          if (book.getContactByIdx(j,c) && !memcmp(e.id,c.id.pub_key,32)) { memcpy(name,c.name,32); break; }
        size_t len=strlen(out);
        snprintf(out+len,140-len,"\n%.32s %s",name,e.password[0] ? "set" : "ACL");
      }
      return true;
    } else if (!strcmp(p,"admin default") || !strncmp(p,"admin default ",14)) {
      p+=13; if (*p) ++p;
      if (strlen(p)>15) return true;
#ifdef HSM_FILE_SOURCE
      RouteSettings& proposed=draft; proposed=settings;
#else
      RouteSettings proposed=settings;
#endif
      ::clean(proposed.common,16); strcpy(proposed.common,p);
      updateSettings(proposed,out); return true;
    } else if (!strncmp(p,"admin set ",10) || !strncmp(p,"admin remove ",13)) {
      bool remove=p[6]=='r'; p+=remove ? 13 : 10;
      Contact c;
      if (!resolve(p,c,book,out) || (remove && *p) || strlen(p)>15) return true;
      if (!remove && c.type!=RouteRepeater && c.type!=RouteSensor) {
        strcpy(out,"ERR expected a sensor or repeater"); return true;
      }
#ifdef HSM_FILE_SOURCE
      RouteSettings& proposed=draft; proposed=settings;
#else
      RouteSettings proposed=settings;
#endif

      if (!proposed.change(c.id.pub_key,remove ? nullptr : p)) {
        ::clean(&proposed,sizeof(proposed));
        strcpy(out,remove ? "ERR no override" : "ERR override table full"); return true;
      }
      updateSettings(proposed,out); return true;
    } else if (!strncmp(p,"hop ",4)) {
      p+=4; Contact c;
      if (!resolve(p,c,book,out) || *p) return true;
      if (c.type!=RouteRepeater) { strcpy(out,"ERR hop must be a repeater"); return true; }
      if (!manual) { route.count=0; route.finalQ=NoSignal; }
      if (route.count==MaxHops) { strcpy(out,"ERR ten hop limit"); return true; }
      for (unsigned i=0;i<route.count;i++) if (!memcmp(route.via[i].id,c.id.pub_key,32)) {
        strcpy(out,"ERR duplicate hop"); return true;
      }
      route.via[route.count].copy(c); route.via[route.count++].signal=NoSignal;
      manual=true; planned=false; strcpy(message,"Manual route");
    } else if (!strncmp(p,"route ",6) || !strncmp(p,"loraota ",8)) {
      bool view=*p=='r'; p+=view ? 6 : 8;
      bool retry=!view && !strncmp(p,"retry ",6);
      if (retry) p+=6;
      Contact c;
      if (!resolve(p,c,book,out) || *p) return true;
      if (c.type!=RouteRepeater && c.type!=RouteSensor) {
        strcpy(out,"ERR target must be a sensor or repeater"); return true;
      }
      if (!mode) { strcpy(out,"ERR set hsm freq first"); return true; }
      if (!view && !continuous && allowance && allowance<lease) { strcpy(out,"ERR allowance below lease"); return true; }
      if (retry) {
        if (!retryRoute.count || !companion_ota::validEntry(recovery) ||
            memcmp(recovery.peer,c.id.pub_key,32) || recovery.session.frequency!=hz[0]) {
          strcpy(out,"ERR no matching HSM session"); return true;
        }
        route=retryRoute; manual=retryManual;
      }
      if (manual) for (unsigned i=0;i<route.count;i++)
        if (!memcmp(route.via[i].id,c.id.pub_key,32)) { strcpy(out,"ERR target is a hop"); return true; }
      preview=view; retrying=retry; planned=false; backup.count=0; targetNode.copy(c);
      if (manual || retry) {
        activate();
        if (view) { status(out,local); return true; }
      } else {
#ifdef HSM_FILE_SOURCE
        void* mem=malloc(sizeof(AutoRoute));
#else
        void* mem=ps_malloc(sizeof(AutoRoute));
#endif
        if (!mem) { strcpy(out,"ERR routing memory"); return true; }
        search=new(mem) AutoRoute();
        if (!search->init(c,book,settings)) {
          freeSearch(); strcpy(out,"ERR no eligible relays or too many. Check favorites or overrides"); return true;
        }
        seq=controllerRandom()%3844; transition(Discover,0);
        strcpy(out,"OK discovering. Use hsm state"); return true;
      }
    } else if (!strncmp(p,"freq ",5)) {
      p+=5; if (!*p || strlen(p)>=sizeof(settings.pool)) return true;
#ifdef HSM_FILE_SOURCE
      RouteSettings& proposed=draft; proposed=settings;
#else
      RouteSettings proposed=settings;
#endif

      memset(proposed.pool,0,sizeof(proposed.pool)); strcpy(proposed.pool,p);
      updateSettings(proposed,out); return true;
    } else if (!strncmp(p,"provision ",10)) {
      if (!p[10] || strlen(p+10)>=sizeof(provision)) return true;
      strcpy(provision,p+10);
    } else if (!strncmp(p,"limits ",7)) {
      p+=7; uint32_t seconds,bytes;
      if (!field(p,seconds,3600) || seconds<60 || !number(p,bytes,MaxImage) || bytes<lora_sender::CHUNK) return true;
      lease=seconds; part=bytes;
    } else if (!strncmp(p,"allowance ",10)) {
      uint32_t seconds;
      if (!number(p+10,seconds,3600) || seconds<lease) return true;
      allowance=seconds;
    } else if (!strcmp(p,"send") || !strcmp(p,"retry") || !strncmp(p,"target ",7)) {
      strcpy(out,"ERR use hsm loraota [retry] <target>"); return true;
    } else return true;
    strcpy(out,"OK"); return true;
  }
  bool login(const uint8_t* from,bool admin) {
    if (search) return search->login(from,admin);
    if (!waiting || (step!=Login && step!=TargetLogin) || memcmp(from,peer[pos].id,32)) return false;
    strcpy(answer,admin ? "OK" : "ERR admin login"); ready=true; return true;
  }
  bool reply(const uint8_t* from,const char* text) {
    if (search) return search->reply(from,text);
    if (!waiting || step==Login || step==TargetLogin || memcmp(from,peer[pos].id,32) ||
        strncmp(text,tag,3) || strlen(text+3)>=sizeof(answer)) return false;
    strcpy(answer,text+3); ready=true; return true;
  }
  void reject(const char* why) { stop(why); }
  void cancel() {
    stop("Cancelled");
  }
  template<class Send,class DiscoverRadio>
  void tick(TransferCLI& local,Ownership& owner,const uint8_t* self,Send send,DiscoverRadio discover) {
    if (step==Discover) {
      search->tick(settings,*provision,seq,send,discover);
      if (!search->done()) return;
      if (!search->best(route)) { stop("No eligible HSM path to target"); return; }
      if (!preview && !*provision) search->alternate(route,backup);
      freeSearch(); activate(); return;
    }
    if (!busy() || picking()) return;
    char buf[165]{};
    if (result()) {
      if (local.busy() || file) {
        local.command("hsm cancel",buf,owner,self,nullptr,false);
        file=nullptr;
      }
      return;
    }
    uint32_t now=millis();
    if (step==Budget && !pos && !continuous) local.senderLimit(allowance ? allowance : lease);
    if (step==Sending) {
      if (!local.busy()) {
        if (!local.finished()) {
          if (!local.sentData() && alternative(true)) return;
          stop("HSM transfer failed");
        }
        else transition(ReleasePath,1,2500);
      }
      return;
    }
    if (waiting) {
      if (ready) accept(local);
      else if (now-sentAt>45000) {
        if (pos && step>=Login && step<=Left && alternative(false)) return;
        stop(step==Handoff ? "OTA result unknown" : "Peer timeout");
      }
      return;
    }
    if (!survey::due(now,next)) return;
    request(buf+3);
    if (step==Right && !buf[3]) { stop("Random source unavailable"); return; }
    if (!pos) {
      local.command(buf+3,answer,owner,self,nullptr,false);
      accept(local);
    } else {
      bool auth=step==Login || step==TargetLogin;
      const char* alphabet="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
      ++seq; tag[0]=alphabet[seq/62%62]; tag[1]=alphabet[seq%62]; tag[2]='|';
      memcpy(buf,tag,3);
      if (step==Arm) companion_ota::track(arm,peer[pos].id,buf,now);
      sentAt=now; waiting=true;
      if (!memcmp(peer[pos].id,self,32) || !send(peer[pos].id,auth,auth ? buf+3 : buf)) {
        if (step<Login || step>Left || !alternative(false)) stop("Contact or TX failed");
      }
    }
    ::clean(buf,sizeof(buf));
  }
};
} }
