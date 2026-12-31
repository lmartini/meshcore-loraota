#include "../meshcore/Commands.h"
#include "../radio/Ownership.h"
#include <cassert>
#include <string>
using namespace hsm::survey;

struct Mock {
  uint32_t ms=0, hz=910525000;
  Record saved[2];
  bool valid[2]{},failWrite=false,rx=false,low=false,failTune=false,failRead=false,failRestore=false;
  unsigned reads=0,tunes=0,restores=0;
  bool held=false;
  bool write(unsigned i,const Record& r) {
    saved[i]=r; valid[i]=true;
    if (failWrite) ++saved[i].check;
    return true;
  }
  bool read(unsigned i,Record& r) {
    if (!valid[i]) return false;
    r=saved[i]; return true;
  }
  void verifier(const char*,uint8_t* bytes) { memset(bytes,9,32); }
  uint32_t now() { return ms; }
  unsigned jitter() { return 1000; }
  uint32_t home() { return 910525000; }
  bool healthy() { return !low; }
  bool available() { return !rx && !held; }
  bool acquire() { return available() && (held=true); }
  bool tune(uint32_t freq) { assert(held); hz=freq; ++tunes; return !failTune; }
  bool sample(uint8_t& x) {
    assert(held);
    x=(reads++%10)==9 ? 190 : hz==912000000 ? 230 : 220;
    return !failRead;
  }
  bool restore() {
    assert(held);
    ++restores;
    if (failRestore) return false;
    hz=home(); held=false; return true;
  }
};
struct Fixture {
  Mock io;
  Commands c;
  char reply[160]{};
  Fixture() { c.begin(io.ms,1000); }
  std::string call(const std::string& text,bool admin=true,bool remote=false,
                   bool blocked=false,bool queued=false) {
    memset(reply,0,sizeof(reply));
    bool handled=c.command(io,text.c_str(),reply,admin,remote ? reply : nullptr,
                           blocked,queued,io.home());
    assert(handled && strlen(reply)<140); return reply;
  }
  void ok(const std::string& t) { assert(call(t).find("OK")==0); }
  void fail(const std::string& t) { assert(call(t).find("ERR")==0); }
  void tick(unsigned dt=1,bool block=false,bool queue=false) {
    io.ms+=dt; c.tick(io,block,queue); assert(io.held==c.owns());
  }
  void pump(unsigned n) { while (n--) tick(); }
};
static void settings() {
  Fixture f;
  f.fail("set hsm.enable on");
  assert(f.call("set hsm.password private",false)=="ERR admin only");
  f.ok("set hsm.password private"); f.ok("set hsm.enable on");
  f.ok("set hsm.gfsk on"); f.ok("set hsm.auto on"); f.ok("set hsm.critical on");
  f.ok("set hsm.service.min 2"); f.ok("set hsm.login.timeout 0");
  assert(f.call("get hsm").find("private")==std::string::npos);
  f.fail("set hsm.service.min 256"); f.fail("set hsm.maxhour 3601");
  f.fail("set hsm.freq2 917"); f.ok("set hsm.freq1 912");
  f.ok("set hsm.freq2 917"); f.ok("set hsm.freq3 922");
  assert(f.c.cfg.revision==4 && f.c.cfg.count==3);
  for (auto list:{"912,912.0","910.525","902","928","912e0","912.","912,","921.0000001","-911","0"})
    f.fail(std::string("set hsm.freq ")+list);
  f.io.failWrite=true; f.fail("set hsm.freq 918"); f.io.failWrite=false;
  Commands rebooted; rebooted.load(f.io);
  assert(rebooted.cfg.revision==4 && rebooted.cfg.pool[1]==917000000);
  f.ok("set hsm.password"); assert(!f.c.cfg.enabled && !f.c.cfg.password);
  std::string all="set hsm.freq ";
  for (int i=0;i<51;++i) {
    char part[24]; snprintf(part,sizeof(part),"%s%d.%c00000",i ? "," : "",902+(i+1)/2,i%2 ? '0':'5');
    all+=part;
  }
  f.ok(all);
  assert(f.c.cfg.count==51);
  f.fail(all+",927.6"); f.fail("set hsm.freq+ 927.6");
  assert(f.call("get hsm.freq page 7").find("927.500")!=std::string::npos);
  f.ok("set noise.range 902.5 927.5 0.5");
  for (auto grid:{"902 927 1","902.5 927.5 0.4","912 910 1","912 917 0","912 917 2",
                  "912 917 0.001","912 917 1x","912 917","912 917 0.0000001"})
    f.fail(std::string("scan noise ")+grid);
}
static void manual() {
  Fixture f;
  std::string cmd="scan noise 902.5 927.5 0.5";
  assert(f.call(cmd,false)=="ERR admin only");
  f.io.rx=true; f.fail(cmd); f.io.rx=false; f.io.low=true; f.fail(cmd); f.io.low=false;
  assert(f.call(cmd,true,false,false,true).find("ERR")==0);
  assert(f.call(cmd,true,true).find("OK")==0);
  f.tick(1000); assert(!f.io.held);
  int packet=0,bogus=0;
  f.c.bind("wrong",&bogus); f.c.bind(f.reply,&packet);
  f.c.sent(&bogus,true,f.io.ms); f.tick(1000); assert(f.c.waitingReply());
  f.c.sent(&packet,true,f.io.ms); f.tick(299); assert(!f.io.held);
  f.tick(1,false,true); assert(!f.io.held); f.tick(); assert(f.io.held);
  f.fail("set hsm.freq 912");
  f.pump(5500);
  assert(!f.io.held && f.io.tunes==51 && f.io.reads==5100 && f.io.hz==f.io.home());
  assert(f.c.manualCount()==51 && !f.c.cfg.count && !f.c.cfg.enabled);
  assert(f.c.away>=5100 && f.c.away<6000);
  assert(f.call("get noise 912").find("P10=-115.0 P50=-115.0 P95=-95.0 dBm busy=10%")!=std::string::npos);
  assert(f.call("get noise page 17").find("17/17")!=std::string::npos);
  f.fail("get noise page 18");
  f.call(cmd,true,true); f.c.bind(f.reply,nullptr); assert(!f.c.busy());
  f.call(cmd,true,true); f.c.bind(f.reply,&packet); f.c.sent(&packet,false,0); assert(!f.c.busy());
  f.call(cmd,true,true); f.tick(30000); assert(!f.c.busy());
}
static void background() {
  Fixture f;
  f.ok("set noise.range 912 912 1"); f.ok("set noise.background on");
  f.tick(10000,true); f.tick(10000,false,true); f.io.rx=true; f.tick(10000); f.io.rx=false;
  assert(!f.io.tunes && f.c.skipped==3);
  for (int i=0;i<4;++i) { f.tick(10000); f.pump(20); }
  assert(f.c.visits==4 && f.c.reading(false,0).samples==40 && f.c.reading(false,0).status==0);
  f.ok("scan noise 912 912 1"); f.pump(420);
  assert(f.c.reading(false,0).samples==40 && f.c.reading(true,0).samples==100);
  f.ok("set noise.background off"); f.tick(1801000); assert(f.c.reading(false,0).status==1);
  f.tick(7200000); assert(f.c.reading(false,0).status==4);
}
static void faults() {
  Fixture f; f.io.ms=UINT32_MAX-200; f.c.begin(f.io.ms,0);
  const char* cmd="scan noise 912 914 1";
  f.ok(cmd); f.tick(250); assert(f.c.owns()); f.ok("scan noise cancel"); f.tick();
  assert(!f.c.busy() && f.io.restores==1);
  f.io.failTune=true; f.ok(cmd); f.tick(250); f.io.failTune=false;
  assert(!f.c.busy() && f.c.errors==1);
  f.io.failRead=true; f.io.failRestore=true; f.ok(cmd); f.tick(250); f.tick(3);
  assert(f.c.owns()); f.fail("start loraota 912 60");
  f.io.failRead=f.io.failRestore=false; f.tick(500); assert(!f.c.busy());
  f.ok(cmd); f.tick(250); f.tick(251); assert(!f.c.busy());
  f.ok(cmd); f.tick(250); f.tick(1,true); assert(!f.c.busy());
  f.ok(cmd); f.tick(250); f.tick(1,false,true); assert(!f.c.busy());
  f.ok(cmd); f.tick(250); f.io.low=true; f.pump(104);
  assert(!f.c.busy() && f.io.hz==f.io.home());
}
static void ownership() {
  hsm::Ownership r;
  assert(!r.claim(0,false,true,false)); // queued traffic preempts surveys
  assert(r.reserve() && !r.reserve());
  assert(r.arm(0,100,120) && r.admit(0,40) && !r.admit(40,40));
  assert(!r.claim(99,false,false,false) && !r.claim(100,true,true,false));
  assert(!r.claim(110,false,true,true) && !r.claim(120,false,true,false));
  r.skipExpired(120); assert(!r.pending() && r.reserved());
  assert(r.arm(UINT32_MAX-40,10,30));
  assert(r.admit(UINT32_MAX-40,20) && !r.admit(2,20));
  assert(r.claim(10,false,true,false) && !r.admit(11,1));
  r.cancel(); assert(r.held() && !r.reserve());
  r.restored(); assert(r.admit(12,1) && !r.reserved());
}
int main() {
  ownership();
  settings(); manual(); background(); faults();
  printf("PASS: HSM radio handoff, CLI, persistence, surveys and recovery (%zu bytes host state)\n",sizeof(Commands));
}
