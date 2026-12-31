#pragma once
#include "RouteProbe.h"

namespace hsm { namespace live {
inline uint32_t controllerRandom() {
#ifdef MESHCORE_WIO_L1_OTA
  uint8_t bytes[16]; uint32_t value;
  if (!randomChallenge(bytes)) return 0;
  memcpy(&value,bytes,sizeof(value)); ::clean(bytes,sizeof(bytes));
  return value;
#else
  return esp_random();
#endif
}
struct RouteContact {
  uint8_t id[32]{};
  char name[33]{};
  uint8_t type=0;
  int8_t signal=NoSignal;
  template<class Contact> void copy(const Contact& c) {
    memcpy(id,c.id.pub_key,32); memcpy(name,c.name,32); name[32]=0; type=c.type;
  }
};

struct Path {
  RouteContact via[MaxHops];
  unsigned count=0;
  int finalQ=NoSignal;
};

// Persist only the operator's settings. Overrides follow full public keys
// across contact renames. An empty override explicitly selects ACL login.
struct RouteSettings {
  uint32_t format=0x48535201;
  char common[16]{}, pool[45]{};
  struct Entry { uint8_t id[32]{}; char password[16]{}; } entries[24];
  uint8_t used=0;
  int find(const uint8_t* id) const {
    for (unsigned i=0;i<used;i++) if (!memcmp(entries[i].id,id,32)) return int(i);
    return -1;
  }
  const char* password(const uint8_t* id) const {
    int i=find(id);
    return i<0 ? common : entries[i].password;
  }
  bool change(const uint8_t* id,const char* value) {
    int i=find(id);
    if (!value) {
      if (i<0) return false;
      entries[i]=entries[--used]; ::clean(&entries[used],sizeof(Entry));
      return true;
    }
    if (strlen(value)>15) return false;
    if (i<0) {
      if (used>=sizeof(entries)/sizeof(Entry)) return false;
      i=used++; memcpy(entries[i].id,id,32);
    }
    ::clean(entries[i].password,16); strcpy(entries[i].password,value);
    return true;
  }
  bool valid(survey::Settings& cfg) const {
    if (format!=0x48535201 || used>sizeof(entries)/sizeof(Entry) || common[15] || pool[44]) return false;
    for (unsigned i=0;i<used;i++)
      if (entries[i].password[15] || find(entries[i].id)!=int(i)) return false;
    if (!*pool) return true;
    if (!cfg.list(pool) || (cfg.count!=1 && cfg.count!=3) || !cfg.valid()) return false;
    for (unsigned i=0;i<cfg.count;i++) for (unsigned j=0;j<i;j++)
      if (std::max(cfg.pool[i],cfg.pool[j])-std::min(cfg.pool[i],cfg.pool[j])<500000) return false;
    return true;
  }
};

// Temporary graph in companion RAM. No graph on relay MCUs. A matched
// zero-hop response seeds the search. Only reachable contacts are polled.
class AutoRoute {
#ifdef HSM_FILE_SOURCE
  static constexpr unsigned Capacity=48;
#else
  static constexpr unsigned Capacity=350;
#endif
  struct Vertex {
    RouteContact peer;
    unsigned depth=MaxHops+1;
    int last=NoSignal;
    bool tried=false, allowed=false, hint=false;
    uint32_t scannedAt=0;
  } nodes[Capacity];
  struct Edge { int8_t q=NoSignal; uint8_t minutes=0; } links[Capacity][Capacity];
  struct Cost { unsigned value=UINT32_MAX, previous=Capacity; } cost[MaxHops+1][Capacity];
  enum State { Start, Listen, Choose, Login, Scan, Read, Finished } state=Start;
  unsigned size=0,cur=0,cursor=0;
  uint32_t probe=0,next=0,sent=0,started=0;
  bool waiting=false;
  char tag[4]{};
  RouteContact target;
  int index(const uint8_t* id) const {
    for (unsigned i=0;i<size;i++) if (!memcmp(id,nodes[i].peer.id,32)) return int(i);
    return -1;
  }
  void skip() { waiting=false; state=Choose; }
  bool parse(const char* text) {
    if (strncmp(text,"OK ",3)) return false;
    text+=3;
    size_t n=strlen(text);
    uint8_t page[70];
    if ((n!=4 && n!=72 && n!=140) || !parseHex(text,page,n/2) ||
        (page[0] && page[0]<=cursor)) return false;
    Vertex& v=nodes[cur];
    v.last=int8_t(page[1]);
    for (unsigned i=2;i<n/2;i+=34) {
      int j=index(page+i);
      if (j<0 || unsigned(j)==cur || page[i+33]>=MaxAge/60 || page[i+32]==128) continue;
      links[cur][j].q=int8_t(page[i+32]); links[cur][j].minutes=page[i+33];
    }
    cursor=page[0];
    if (!cursor) {
      v.allowed=true; v.scannedAt=millis();
      for (unsigned i=0;i<size;i++) if (links[cur][i].q!=NoSignal)
        nodes[i].depth=std::min(nodes[i].depth,v.depth+1);
      state=Choose;
    }
    return true;
  }
  // Nominal DATA+ACK airtime, with extra margin on marginal and older
  // observations. This ranks candidate routes. Actual speed comes from training.
  static unsigned price(int q,unsigned minutes=0) {
    unsigned level=q>=32 ? 3 : q>=20 ? 2 : q>=8 ? 1 : 0;
    return Timeline::span(level,false)+Timeline::span(level,true)+
           2*minutes+unsigned(std::max(0,32-q))*3;
  }
  int link(unsigned a,unsigned b,unsigned& age) const {
    const auto& ab=links[a][b]; const auto& ba=links[b][a];
    if (ab.q==NoSignal || ba.q==NoSignal) return NoSignal;
    age=std::max(ab.minutes+(millis()-nodes[a].scannedAt)/60000,
                 ba.minutes+(millis()-nodes[b].scannedAt)/60000);
    return age>=MaxAge/60 ? NoSignal : std::min(ab.q,ba.q);
  }
public:
  template<class Contact,class Book>
  bool init(const Contact& dest,Book& book,const RouteSettings& settings) {
    target.copy(dest);
    unsigned width=1+(dest.out_path_len>>6), hops=dest.out_path_len&63;
    for (int i=0;i<book.getTotalContactSlots();i++) {
      Contact c;
      if (!book.getContactByIdx(i,c) || c.type!=RouteRepeater ||
          !memcmp(c.id.pub_key,target.id,32) ||
          (!c.isFav() && settings.find(c.id.pub_key)<0)) continue;
      if (size==Capacity) return false;
      auto& v=nodes[size++]; v.peer.copy(c);
      // The saved route only prioritizes queries. A hash is not an identity.
      if (width<=3 && width*hops<=sizeof(dest.out_path))
        for (unsigned k=0;k<hops;k++)
          if (!memcmp(c.id.pub_key,dest.out_path+k*width,width)) v.hint=true;
    }
    return size>0;
  }
  void observe(const uint8_t* data,unsigned len,int8_t inbound) {
    if (state!=Listen || survey::due(millis(),next) || !probeReply(data,len,probe) ||
        data[0]!=(0x90|RouteRepeater)) return;
    int i=index(data+6);
    if (i<0) return;
    int q=std::min<int>(inbound,int8_t(data[1]));
    if (q==NoSignal) return;
    nodes[i].peer.signal=int8_t(q); nodes[i].depth=1;
  }
  bool login(const uint8_t* from,bool admin) {
    if (!waiting || state!=Login || memcmp(from,nodes[cur].peer.id,32)) return false;
    waiting=false; state=admin ? Scan : Choose;
    return true;
  }
  bool reply(const uint8_t* from,const char* text) {
    if (!waiting || (state!=Scan && state!=Read) || memcmp(from,nodes[cur].peer.id,32) ||
        strncmp(text,tag,3)) return false;
    waiting=false;
    if (state==Scan && !strcmp(text+3,"OK scan")) {
      cursor=0; next=millis()+ListenMs; state=Read;
    } else if (state!=Read || !parse(text+3)) skip();
    return true;
  }
  const char* current() const { return state==Listen || state==Start ? "first hop" : nodes[cur].peer.name; }
  bool done() const { return state==Finished; }
  template<class Send,class Discover>
  void tick(const RouteSettings& settings,bool provision,unsigned& sequence,Send send,Discover discover) {
    uint32_t now=millis();
    if (waiting) { if (now-sent>=45000) skip(); return; }
    if (state==Start) {
      probe=controllerRandom(); if (!probe) { state=Finished; return; }
      uint8_t data[6]; probeRequest(data,probe,RouteRepeater);
      state=Listen; started=now; next=now+ListenMs;
      if (!discover(data,sizeof(data))) state=Finished;
      return;
    }
    if (state==Listen) {
      if (!survey::due(now,next)) return;
      state=Choose;
    }
    if (state==Choose) {
      unsigned best=Capacity;
      for (unsigned i=0;i<size;i++) {
        const auto& v=nodes[i];
        if (v.tried || v.depth>MaxHops) continue;
        if (best==Capacity || v.depth<nodes[best].depth ||
            (v.depth==nodes[best].depth && v.hint && !nodes[best].hint)) best=i;
      }
      if (best==Capacity) { state=Finished; return; }
      cur=best; nodes[cur].tried=true; state=Login;
    }
    if (state==Finished || (state==Read && !survey::due(now,next))) return;
    const auto* id=nodes[cur].peer.id;
    sent=now; waiting=true;
    if (state==Login) {
      if (!send(id,true,settings.password(id))) skip();
      return;
    }
    const char* alphabet="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    ++sequence; tag[0]=alphabet[sequence/62%62]; tag[1]=alphabet[sequence%62]; tag[2]='|';
    char cmd[150];
    if (state==Scan) {
      char key[65]; hex(key,target.id,32); probe=controllerRandom(); if (!probe) { state=Finished; return; }
      snprintf(cmd,sizeof(cmd),"%shsm scan %lu %u %s %s",tag,(unsigned long)probe,
               unsigned(target.type),key,provision ? "-" : settings.pool);
    } else snprintf(cmd,sizeof(cmd),"%shsm links %lu %u",tag,(unsigned long)probe,cursor);
    if (!send(id,false,cmd)) skip();
  }

  // Bounded shortest path over (contact, hop count). All weights are
  // positive, so a winning path never needs to repeat a node.
  bool best(Path& path,int omit=-1) {
    if (millis()-started>=MaxAge*1000u) return false;
    unsigned winner=Capacity,depth=0,total=UINT32_MAX;
    for (unsigned i=0;i<size;i++) {
      for (unsigned h=1;h<=MaxHops;h++) cost[h][i]=Cost();
      if (nodes[i].allowed && nodes[i].peer.signal!=NoSignal && int(i)!=omit)
        cost[1][i].value=price(nodes[i].peer.signal);
    }
    for (unsigned h=1;h<=MaxHops;h++) for (unsigned i=0;i<size;i++) {
      const auto& v=nodes[i];
      unsigned value=cost[h][i].value;
      if (value==UINT32_MAX || millis()-v.scannedAt>=MaxAge*1000u) continue;
      if (v.last!=NoSignal && value+price(v.last)<total) {
        winner=i; depth=h; total=value+price(v.last);
      }
      if (h==MaxHops || value>=total) continue;
      for (unsigned j=0;j<size;j++) {
        if (!nodes[j].allowed || int(j)==omit) continue;
        unsigned age=0; int q=link(i,j,age);
        if (q==NoSignal) continue;
        auto& step=cost[h+1][j];
        unsigned candidate=value+price(q,age);
        if (candidate<step.value) { step.value=candidate; step.previous=i; }
      }
    }
    if (!depth) return false;
    path.count=depth; path.finalQ=nodes[winner].last;
    while (depth) {
      auto& to=path.via[depth-1];
      to=nodes[winner].peer;
      unsigned prev=cost[depth][winner].previous, age=0;
      if (depth>1) to.signal=int8_t(link(prev,winner,age));
      winner=prev; --depth;
    }
    return true;
  }
  bool alternate(const Path& first,Path& other) {
    for (unsigned i=0;i<first.count;i++)
      if (best(other,index(first.via[i].id))) return true;
    return false;
  }
};
} }
