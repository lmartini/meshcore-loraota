#include "Simulation.h"
#include "Frequency.h"
#include <cassert>
#include <cmath>
using namespace sim;

static void frames() {
  Wire wire;
  Frame f,out;
  Packet p;
  f.session=0x01020304; f.link=3; f.revision=7;
  f.kind=Data;
  f.block.index=900; f.block.size=200; f.block.bytes[199]=123;
  f.seq=0x11223344;
  auto decode=[&](Packet input){return wire.state.decode(input,out,wire.key,f.session,3,7);};
  assert(wire.state.encode(f,p,wire.key) && p.size==240);
  assert(p.bytes[2]==1 && p.bytes[5]==4 && p.bytes[15]==1 && p.bytes[19]==0x44);
  assert(!wire.state.decode(p,out,wire.key,f.session,3,8));
  for (unsigned i=0; i<240; ++i) {
    Packet corrupt=p;
    corrupt.bytes[i]^=1;
    assert(!decode(corrupt));
    corrupt=p; corrupt.size=i;
    assert(!decode(corrupt));
  }
  assert(decode(p) && out.block.bytes[199]==123 && out.block.index==900);
  assert(!decode(p));
  wire.drop(f);
  assert(wire.state.next==3 && wire.state.received==1);
  for (Kind k:{Ack,Poll,Sync,Start,Complete,Abort,Release}) {
    f.kind=k; f.block.size=0;
    f.sync.end=0x100000002ULL;
    assert(wire.state.encode(f,p,wire.key));
    assert(p.size==(k==Ack ? 48u : k==Sync ? 60u : 36u) && decode(p));
    if (k==Sync) assert(out.sync.end==f.sync.end);
  }
  f.kind=Ack; f.appended=true; f.report.rate=34000; f.report.serial=500;
  assert(wire.state.encode(f,p,wire.key) && p.size==72 && decode(p));
  assert(out.report.rate==34000 && out.report.serial==500);
  wire.state.limit=wire.state.next;
  assert(!wire.state.encode(f,p,wire.key));
}

static Plan example(Mode m) {
  Plan p;
  p.mode=m;
  for (unsigned i=0; i<Links; ++i) {
    p.budget[i]=Example[3]; p.level[i]=3;
  }
  assert(p.build());
  return p;
}
static void schedules(Mode m) {
  Plan p=example(m);
  assert(p.cycles==(m==One ? 31u : 85u));
  assert(p.cycleUs==(m==One ? 250000u : 100000u));
  assert(p.capacity()*4/5==(m==One ? 496u : 1360u));
  unsigned count=0, timings=0;
  for (Time t=0; t<Period;) {
    Slot s=p.at(t);
    assert(s.start==t && s.end>t && p.at(s.end-1).kind==s.kind);
    if (s.kind==Timing) ++timings;
    if (s.kind==Payload) {
      assert(s.phase==count%p.groups() && s.cycle==count/p.groups());
      assert(s.end-s.start==50000 && s.reverse-s.start==37720);
      unsigned used=0;
      for (unsigned i=s.phase; i<Links; i+=p.groups()) {
        assert(!(used&(3u<<i)));
        used|=3u<<i;
        for (unsigned j=s.phase; j<i; j+=p.groups()) assert(p.hz(i)!=p.hz(j));
      }
      ++count;
    }
    t=s.end;
  }
  assert(count==p.groups()*p.cycles && timings==5);
  assert(p.at(Period).cycle==p.cycles && p.at(p.expiry).kind==Outside);
  Time first=100000+(m==One ? 100000 : p.cycleUs);
  assert(p.at(first).phase==p.group(2));
  assert(first+p.cycleUs-100000==(m==One ? 350000u : 200000u));
  Plan q=p;
  q.budget[2].forward+=50000; q.boundary=Period; q.first=p.cycles; q.revision++;
  assert(q.build() && q.cycleUs==(m==One ? 300000u : 150000u));
  Revision r;
  assert(r.prepare(p,q,1,3,1,7*Second,true));
  assert(!r.commit(2,4,Period,2) && !r.commit(2,3,Period,Period));
  assert(r.advance(p,Period-1) && !r.advance(p,Period));
  assert(!r.commit(1,3,Period,Period));
  Revision good;
  assert(good.prepare(p,q,1,5,1,7*Second,true) && good.commit(2,5,Period,2));
  Plan copy=p;
  assert(good.advance(copy,Period) && copy.at(Period).cycle==p.cycles);
  ++q.expiry; assert(!q.follows(p,0));
  q=p;
  q.expiry=10000;
  assert(q.build() && q.at(0).kind==Idle && q.at(0).end==q.expiry);
  q.service=6;
  assert(!q.build() && q.at(0).kind==Outside);
  q=p;
  q.first=UINT32_MAX-1;
  assert(!q.build());
  q=p; q.service=5;
  assert(!q.build(1,4*Second));
  q=p;
  q.budget[1].forward+=7143;
  q.budget[2].forward+=200000;
  assert(q.build());
  assert(std::abs(160.0*Second/q.cycleUs-(m==One ? 350 : 521))<1);
}

static void clocks() {
  Calibration c;
  assert(!c.sample(1,2,true,100,1100,2100,1200));
  for (unsigned i=1;i<=5;++i)
    assert(c.sample(i,i,true,1000,1580,3580,3160));
  int64_t offset; uint32_t delay;
  assert(c.estimate(offset,delay,100) && offset==500 && delay==80);
  Clock clk;
  clk.calibrate(1000,offset,delay);
  Frame f;
  f.kind=Sync; f.seq=f.sync.id=1; f.sync.end=Second;
  auto accept=[&](bool parent) {
    return clk.receive(f,parent,f.seq,0,f.sync.end,f.sync.end+580,1000);
  };
  assert(!accept(false) && accept(true) && !accept(true));
  assert(clk.read(Second+580)==Second+80);
  Frame stale=f;
  stale.seq=2; stale.sync.end=3*Second;
  assert(!clk.receive(stale,true,2,0,3*Second,3*Second+580,1000));
  assert(clk.origin==Second && clk.sequence==1);
  clk.miss();
  assert(clk.state==Holdover);
  ++f.seq; ++f.sync.id; f.sync.end+=2*Second;
  f.sync.cycle=1; assert(!accept(true)); f.sync.cycle=0;
  assert(accept(true) && clk.state==Tracking);
  assert(!clk.permit(4*Second,8*Second,700,100,1000));
  assert(clk.state==Silent && !clk.permit(5*Second,6*Second,0,0,1000));
  for (unsigned i=0; i<2; ++i) {
    ++f.seq; ++f.sync.id; f.sync.end+=2*Second;
    assert(accept(true) && clk.state==(i ? Tracking : Silent));
  }
  assert(!clk.track(8*Second+580,8*Second,false,1000));
  assert(clk.origin==7*Second);
  assert(!clk.permit(17*Second,17*Second+1,0,0,1000));
  assert(clk.timedOut(27*Second));
}

static void windows() {
  Receiver rx;
  Sender tx;
  Frame burst[8],extra;
  tx.grant=8;
  tx.speed.configure(1,15);
  for (unsigned i=0; i<16; ++i) {
    Block b; b.index=i; b.size=200;
    assert(tx.push(b));
  }
  assert(!tx.push(Block()));
  for (auto& f:burst) assert(tx.send(f));
  assert(!tx.send(extra));
  unsigned stores=0;
  auto save=[&](const Block&){ ++stores; return true; };
  assert(!rx.accept(0,burst[0].block,3200,[](const Block&){return false;}));
  for (unsigned i=1; i<8; ++i) assert(rx.accept(i,burst[i].block,3200,save));
  assert(rx.receipt(0).map==127);
  assert(!tx.acknowledge(rx.receipt(0)) && tx.speed.clean==0);
  assert(tx.expire(1)==1 && tx.send(extra) && extra.seq==0);
  assert(rx.accept(0,extra.block,3200,save) && rx.accept(0,extra.block,3200,save));
  assert(stores==8 && rx.rx.base==8 && tx.acknowledge(rx.receipt(0))==8);
  assert(tx.speed.clean==7 && !tx.acknowledge(rx.receipt(0)));
  assert(tx.speed.retries==1 && tx.speed.clean==7);
  tx.grant=8;
  assert(!tx.send(extra));
  rx.release(8);
  tx.acknowledge(rx.receipt(0));
  assert(tx.send(extra) && extra.seq==8);
  Pace pace;
  Report r;
  r.rate=2000; r.serial=1; r.peak=70;
  pace.plan(2000);
  assert(pace.report(r,1,2000) && pace.rate==800 && !pace.report(r,2,2000));
  r.peak=90; ++r.serial;
  assert(pace.report(r,3,2000) && !pace.ready(0,4,Second));
  r.peak=49; ++r.serial;
  assert(pace.report(r,4,2000) && pace.rate==800);
  assert(pace.ready(31,5,Second) && !pace.ready(32,5,Second));
  assert(!pace.ready(1,4+3*Second,Second));
  Throughput loaded;
  loaded.observe(0,true,0);
  loaded.observe(10*Second,true,8000);
  assert(loaded.estimate(1600)==800);
  loaded.observe(11*Second,false,0);
  assert(loaded.estimate(1600)==1600);
  Pace paced;
  paced.plan(2000);
  unsigned sends=0;
  for (unsigned i=0;i<100;++i) {
    paced.opportunity();
    if (paced.ready(0,0,Second)) { paced.sent(); ++sends; }
  }
  assert(sends==80 || sends==81);
  Repair repair;
  r.map=1;
  assert(repair.check(r,0,1,false)==Repair::Wait);
  for (int i=1; i<=3; ++i) assert(repair.check(r,i,1,false)==Repair::Resend);
  assert(repair.check(r,4,1,false)==Repair::Stop);
}
static void accounting() {
  Route route;
  route.revision=1;
  for (unsigned i=0; i<Nodes; ++i) route.node[i].key[31]=i+1;
  assert(route.valid(1,63) && !route.valid(2,63) && !route.valid(1,61));
  route.node[2]=route.node[3]; assert(!route.valid(1,63));
  Grant g;
  Identity client=route.node[0];
  assert(!g.login(client,0,false,true,true) && !g.login(client,0,true,false,true));
  assert(!g.login(client,0,true,true,false));
  Limits l;
  l.user=55*Second; l.site=120*Second;
  Ledger ledger;
  Request r;
  r.client=client; r.counter=r.session=r.object=r.length=r.route=r.modes=1;
  r.duration=50*Second;
  Session s;
  assert(g.login(client,0,true,true,true,2*Second) && g.authorize(r,0,true));
  assert(!g.authorize(r,0,true));
  auto reserve=[&](){return s.reserve(r,g,ledger,l,0,47*Second,10*Second,true);};
  ++r.length; assert(!reserve()); --r.length;
  assert(reserve() && reserve() && ledger.available(client,0,l)==8*Second);
  assert(s.poll(30*Second)==SetupTimeout);
  assert(!s.advance(Armed,0,true));
  for (State next:{Ready,Tested,Armed}) assert(s.advance(next,0,true));
  Plan p=example(One); p.boundary=p.epoch=3*Second; p.expiry=53*Second;
  assert(p.build() && !s.commit(g,p,2*Second));
  assert(!s.commit(g,p,1)); // A fresh session must start at level zero.
  for (unsigned i=0;i<Links;++i) { p.level[i]=0; p.budget[i]=Example[0]; }
  assert(p.build());
  assert(s.commit(g,p,1));
  assert(s.poll(p.epoch)==None && s.poll(23*Second)==StartTimeout);
  s.radio(Second,true); s.radio(3*Second,false);
  assert(s.start(3*Second,true,0));
  assert(s.poll(4*Second)==None && s.poll(4*Second,true)==Revoked);
  assert(s.poll(p.expiry)==Lease);
  s.radio(3*Second,true); s.radio(39*Second,false);
  s.finish(43*Second,Released,ledger,l);
  assert(ledger.available(client,44*Second,l)==17*Second);
  assert(!ledger.reserve(client,50*Second,Second,Second,l));
  l.user=100*Second;
  assert(ledger.available(route.node[1],104*Second,l)==82*Second);
  assert(ledger.reserve(client,104*Second,Second,Second,l));
  ledger.restart(105*Second,l);
  assert(ledger.available(client,106*Second,l)==61*Second);
  assert(ledger.available(client,3800*Second,l)==100*Second);
  s.state=Active; s.expiry=300*Second; s.progressAt=0;
  s.progress(119*Second,0);
  assert(s.poll(120*Second)==NoProgress);
  Backlog b;
  assert(b.observe(3,3,30,true,false,true)==3);
  assert(b.observe(3,3,30,true,false,true)==4);
  assert(b.observe(4,3,80,false,false,true)==5);
  for (unsigned i=0; i<3; ++i)
    assert(b.observe(5,3,10,false,false,true)==(i==2 ? 4u : 5u));
  assert(!b.observe(5,3,90,true,true,true));
}

static void frequencies() {
  SitePool pool[Nodes];
  uint32_t hz[]={912000000,917000000,922000000};
  unsigned db[6][3]={{116,113,108},{115,116,110},{105,117,115},
                     {116,104,117},{117,115,106},{111,116,114}};
  for (unsigned i=0; i<Nodes; ++i) {
    pool[i].eligible=7;
    for (unsigned j=0; j<3; ++j) {
      pool[i].ordered[j]=hz[j];
      pool[i].noise[j].status=0;
      pool[i].noise[j].samples=40; pool[i].noise[j].age=10;
      pool[i].noise[j].p95=2*db[i][j];
    }
  }
  auto pick=[&](Mode m){return hsm::select(pool,hz,3,m,1000000);};
  Selection best=pick(Three);
  assert(best.worst==230 && !memcmp(best.hz,hz,sizeof(hz)));
  assert(pick(One).hz[0]==hz[2]);
  pool[2].noise[1].samples=39;
  assert(pick(One).hz[0]==hz[0]);
  pool[2].noise[1].samples=40;
  pool[2].noise[1].status=1;
  assert(pick(One).hz[0]==hz[0]);
  pool[1].fixed=pool[4].fixed=true;
  std::swap(pool[1].ordered[1],pool[1].ordered[2]);
  assert(!pick(Three).found && pick(One).hz[0]==hz[0]);
  pool[5].eligible=0; assert(!pick(One).found);
  Survey survey;
  uint8_t data[10]={240,230,230,230,230,230,230,230,230,180};
  for (unsigned i=0;i<4;++i) survey.add(i*10,data);
  assert(!survey.add(30,data));
  Noise n=survey.summarize(40);
  assert(n.samples==40 && n.floor==240 && n.p95==180 && n.busy==10 && !n.status);
  uint8_t record[10];
  n.write(record);
  Noise copy;
  assert(copy.read(record) && copy.age==10 && copy.median==230);
  assert(survey.summarize(2000).status==1 && survey.summarize(8000).status==4);
}

static void scenarios(Mode m, bool reverse) {
  Options o;
  o.mode=m; o.reverse=reverse; o.lease=900; o.bytes=40001;
  auto run=[&](const char* fault, Reason expected) {
    o.fault=fault;
    Stats s=Network(o).run();
    if (s.reason!=expected) fprintf(stderr,"mode=%d reverse=%d fault=%s got=%d expected=%d\n",
                                   m,reverse,fault,s.reason,expected);
    assert(s.reason==expected && s.restored && s.peak<=16);
    assert(s.verified==(expected==Released));
    return s;
  };
  assert(run("interference",Released).mode==One);
  for (auto fault:{"legacy","login","no-channel"}) assert(!run(fault,Fault).delivered);
  for (auto fault:{"setup","test","arm"}) {
    Stats partial=run(fault,SetupTimeout);
    assert(partial.setup==30*Second && !partial.away[0] && !partial.delivered);
  }
  for (auto fault:{"initial-commit","start"}) {
    Stats partial=run(fault,StartTimeout);
    assert(partial.elapsed==20*Second && !partial.delivered);
    for (auto count:partial.frames) assert(count==0);
    if (!strcmp(fault,"initial-commit")) assert(!partial.away[3]);
  }
  assert(!run("release",Released).receipt);
  run("revoke",Revoked);
  assert(run("data",Released).retries==1);
  assert(run("rejoin",Released).suppressed);
  assert(run("slow",Released).changes>=2);
  Stats stall=run("stall",Released);
  assert(stall.peak==16 && !stall.duplicates && (m==One || stall.blocked));
  o.lease=2; assert(run("",Lease).elapsed==2*Second);
  o.lease=900; o.loss=100;
  assert(run("",NoProgress).elapsed==120*Second+100000);
  o.loss=0; o.drift=10000; assert(!run("",Fault).delivered);
  o.drift=20;
  assert(run("ack",Released).duplicates==1);
  assert(run("sync",Released).missed==1);
  assert(run("weak",Released).retries==5);
  assert(run("blackout",Released).recoveries==1);
  assert(run("partition",ClockLoss).suppressed);
  for (auto loss:{"prepare","ready","commit"}) assert(run(loss,PlanLoss).changes==0);
  run("reset",Fault); run("cancel",Cancelled);
  o.resume=2000; assert(run("",Released).delivered==38001);
  o.resume=0; o.loss=2; o.ackLoss=1;
  assert(run("",Released).retries);
  o.loss=o.ackLoss=0; o.gfsk=true;
  Stats probe=run("probe",Released);
  assert(probe.recoveries==1 && probe.probes==18);
  assert(run("",Released).probes==15);
  o.gfsk=false; o.critical=true;
  assert(run("",Released).maxService==3);
  o.backlog=50;
  assert(run("",Overload).drops);
  o.backlog=0; o.critical=false;
  o.bytes=1;
  assert(!run("",Released).changes);
  o.bytes=200000;
  Stats s=run("",Released);
  for (auto count:s.frames) assert(count==1000);
  assert(!s.retries && !s.suppressed && s.receipt && s.mode==m);
  for (unsigned n=0;n<Nodes;++n) {
    assert(s.away[n]+s.service==s.elapsed);
    assert(s.tx[n]>0 && s.tx[n]<=s.away[n]);
  }
}

static void adaptation() {
  Speed s;
  assert(!s.configure(14,31));
  assert(s.configure(11,31) && s.ceiling==1);
  s.progress(true,true);
  assert(!s.pending);
  s.progress(true);
  assert(s.activate(0,1));
  for (unsigned i=0;i<19;++i) { s.retire(true,1); s.progress(true); }
  assert(!s.pending && s.clean==19);
  s.expired(0,1);
  assert(!s.clean && s.retries==1);
  for (unsigned i=0;i<20;++i) { s.retire(true,1); s.progress(true); }
  assert(s.activate(0,2) && !s.retries);
  for (unsigned i=0;i<20;++i) { s.retire(true,2); s.progress(true); }
  assert(s.activate(0,3));
  for (unsigned i=0;i<49;++i) { s.retire(true,3); s.progress(true); }
  assert(!s.pending);
  s.retire(true,3); s.progress(true);
  assert(s.pending && !s.eligible(0));
  for (unsigned i=0;i<2;++i) s.trial(0,true);
  assert(!s.activate(0,4));
  s.trial(0,false);
  assert(s.ceiling==3 && !s.eligible(12*Second-1) && s.activate(12*Second,0));
  assert(s.configure(15,15));
  s.progress(true);
  assert(s.activate(0,3));
  for (unsigned i=0;i<60;++i) { s.retire(true,3); s.progress(true); }
  assert(!s.pending);
}

int main() {
  frames(); adaptation(); clocks(); windows(); accounting(); frequencies();
  double rates[2]{};
  for (Mode m:{One,Three}) {
    schedules(m);
    for (bool reverse:{false,true}) scenarios(m,reverse);
    double sample[5];
    for (unsigned i=0; i<5; ++i) {
      Options o; o.mode=m; o.lease=600; o.seed=i;
      auto s=Network(o).run();
      assert(s.verified && s.restored && !s.retries && s.delivered==100000);
      sample[i]=s.rate();
      printf("HSM-%d seed=%u 100000 B  %.3fs  %.1f B/s  idle %.3fs\n",
             m,i,double(s.elapsed)/Second,s.rate(),double(s.idle)/Second);
    }
    std::sort(sample,sample+5);
    rates[m==Three]=sample[2];
  }
  double ratio=rates[1]/rates[0];
  printf("Median HSM-3/HSM-1 %.3fx, Sender %zu bytes, Session %zu bytes\n",
         ratio,sizeof(Sender),sizeof(Session));
  assert(ratio>=2.0);
  puts("PASS: portable core and six-node simulation");
}
