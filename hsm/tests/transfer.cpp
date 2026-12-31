#include "Transfer.h"
#include "Crypto.h"
#include <cassert>
#include <cstdio>
using namespace hsm;
using namespace hsm::live;
static Node n[MaxHops+1];
static bool run(unsigned hops,unsigned mode,bool rev,int fault=0,unsigned length=8192) {
  Wire wire[MaxHops][2];
  unsigned long concurrent=0,retries=0;
  bool fast=false,critical=false,congested=false;
  for (unsigned i=0;i<=hops;i++) {
    n[i]=Node(); Manifest m;
    m.pos=i;m.hops=hops;m.reverse=rev;m.mode=mode;m.id=93;m.length=length;
    m.seconds=3600;m.floor=i==hops/2 ? (fault==7 ? 5 : 3) : 1;
    for(unsigned j=0;j<mode;j++)m.hz[j]=912000000+5000000*j;
    assert(m.valid());
    n[i].begin(m);
    if(i==m.source())for(unsigned j=0;j<length;j++)n[i].object[j]=uint8_t(j*131+47);
  }
  bool dropped=false,slower=false,shrunk=false;
  unsigned lost=0;
  unsigned start=rev?hops:0, last=hops-start;
  for(unsigned p=0;p<360;p++) {
    if(p)for(unsigned i=0;i<=hops;i++)
      if(!n[i].nextPeriod(i==hops/2 && p==2 ? 82 : 0,fault==6 && p==3))return false;
    Event prev[MaxHops+1]{};
    for(unsigned ms=0;ms<10000;ms++) {
      Event evt[MaxHops+1];
      for(unsigned i=0;i<=hops;i++){
        Node& a=n[i];
        evt[i]=a.timeline.at(a.m,p,ms);
        if(ms==prev[i].end)a.finish(prev[i]);
        prev[i]=evt[i];
      }
      unsigned mask=0,txCount=0;
      for(unsigned i=0;i<=hops;i++) {
        Node& a=n[i]; auto e=evt[i];
        if(!e.involved(i)||e.start!=ms||e.from!=i)continue;
        Frame f;
        if(!a.build(e,f))continue;
        auto r=evt[e.to];
        if(r.to!=e.to || r.from!=i || r.stage!=e.stage || r.level!=e.level ||
           r.hz!=e.hz || r.start!=e.start || r.end!=e.end)return false;
        assert(!(mask & ((1u<<i)|(1u<<e.to))));
        mask|=(1u<<i)|(1u<<e.to);
        if(e.stage==File) {
          ++txCount;
          if(e.level==3)fast=true;
          if(fast && e.level==2)slower=true;
        }
        auto& channel=wire[e.link][i>e.to];
        if(fault==5 && e.stage==File && e.reply && e.level==3 && lost<5) {
          ++lost;channel.drop(f);continue;
        }
        if(!dropped && ((fault==1 && e.stage==File && e.reply && n[e.to].dataSent) ||
           (fault==2 && e.stage==CommitPath && e.link==0) ||
           (fault==3 && e.stage==Paired && e.reply))) {
          dropped=true;channel.drop(f);continue;
        }
        Frame got=channel.pass(f);
        if(!n[e.to].receive(r,got,[&](const uint8_t* b,unsigned size,const uint8_t*) {
          return fault!=4 && size==length && !memcmp(b,n[start].object,size);
        }))return false;
      }
      if(txCount>1)++concurrent;
    }
    for(unsigned i=0;i<=hops;i++){
      if(!n[i].active())return false;
      assert(n[i].timeline.service==n[0].timeline.service);
      assert(n[i].timeline.service>=3);
      if(congested && n[i].timeline.service<5)shrunk=true;
      critical|=n[i].timeline.service==3;
      congested|=n[i].timeline.service==5;
    }
    if(n[0].complete) {
      for(unsigned i=0;i<=hops;i++){assert(n[i].complete);retries+=n[i].retrans;}
      assert(n[last].verified && !memcmp(n[last].object,n[start].object,length));
      assert((critical || fault==7) && (length<2000 || (fast && congested)));
      if(length>=2000)assert((mode==3)==bool(concurrent));
      if(fault==1)assert(dropped && retries);
      if(fault==5)assert(slower && lost==5);
      if(hops==5 && length==8192)assert(shrunk);
      printf("PASS %u hops HSM-%u %s %u B periods=%u simultaneous=%lu retries=%lu\n",
        hops,mode,rev?"reverse":"forward",length,p+1,concurrent,retries);
      return true;
    }
  }
  return false;
}
static void streamSchedule() {
  for (unsigned h=1;h<=MaxHops;h++) for (unsigned mode:{1u,3u}) {
    if (mode==3 && h<3) continue;
    Manifest m; m.hops=h; m.mode=mode; m.stream=true;
    for (unsigned service=1;service<=5;service++) {
      Timeline t; t.service=service;
      unsigned at=t.controlEnd(m,9);
      Event direct=t.at(m,9,at);
      assert(direct.stage==Direct && direct.start==at && direct.end>=at+300);
      assert(t.at(m,9,direct.end-1).stage==Direct);
      Event data=t.at(m,9,direct.end);
      assert(data.stage==File && !data.reply && data.start==direct.end);
      assert(t.at(m,9,data.end).reply && t.at(m,9,data.end).end<=t.close());
      assert(t.at(m,9,t.close()).stage==Home);
    }
  }
}
static void continuousSchedule() {
  for (unsigned hops=1;hops<=MaxHops;hops++) {
    Manifest m; m.continuous=m.stream=true; m.hops=hops; m.mode=hops<3 ? 1 : 3;
    for (unsigned service=1;service<=5;service++) {
      Timeline t; t.service=service;
      unsigned previous=0;
      for (unsigned q=7;q<=63;++q) {
        Decision offer,commit;
        offer.direct=q; offer.load=3;
        Frame f; offer.write(f);
        assert(commit.read(f,m) && commit.direct==q && commit.load==3);
        t.directMs=50*commit.direct;
        auto e=t.at(m,10,t.controlEnd(m,10));
        assert(e.stage==Direct && e.end>=e.start+300 && e.end>=previous);
        previous=e.end;
        auto slot=t.at(m,10,e.end);
        assert(slot.stage==File && t.at(m,10,slot.end).end<=t.close());
        assert(t.at(m,10,t.close()).stage==Home);
        Manifest old=m; old.continuous=false;
        assert(!commit.read(f,old));
      }
    }
  }
}
int main(){
  continuousSchedule();
  streamSchedule();
  for(unsigned h=1;h<=MaxHops;h++)for(bool r:{false,true}) {
    assert(run(h,1,r,1));
    if(h>=3)assert(run(h,3,r,1));
  }
  assert(run(10,1,false,7,1200));
  assert(run(10,3,true,7,1200));
  assert(!run(10,3,false,2));
  assert(!run(10,3,true,3));
  assert(run(1,1,true,0,1));
  assert(run(1,1,false,5));
  assert(!run(5,3,false,6));
  assert(!run(5,3,false,2));
  assert(!run(5,3,true,3));
  assert(!run(1,1,false,4));
}
