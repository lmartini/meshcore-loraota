// Exercise the firmware, including LastHop and the actual ESP32 receiver.
// Substitute the radios, entropy, clocks, flash and MeshCore message delivery.
#include <cstring>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <algorithm>
#include <stdint.h>
#include <vector>
#include "../../src/helpers/esp32/lora_ota/Receiver.h"
#define Vision_Master_E290 1
#define HSM_REPEATER 1
#define ESP32 1
#define P_LORA_DIO_1 14

static uint32_t esp_random(){ static unsigned id=123; return ++id; }
static int digitalRead(int);
static void delayMicroseconds(int){}
static lota_receiver_t targetRadio;
#define IRAM_ATTR
#define RADIOLIB_SX126X_IRQ_ALL 65535
#define RADIOLIB_SX126X_IRQ_TX_DONE 1
#define RADIOLIB_SX126X_IRQ_RX_DONE 2
#define RADIO_CLASS TestRadio
#define HSM_MIN_CENTER_HZ 902250000UL
#define HSM_MAX_CENTER_HZ 927750000UL
static unsigned now,which,hops;
static unsigned lastActivity,configs,statusFrames,acksLost,fallbacks,firstWrite;
static unsigned benchHops,lossEvery,attempts,lost;
static bool stall;
static void* ps_malloc(size_t n) {
  assert(!which || (which==hops && n==65536));
  if (which && getenv("HSM_NO_PSRAM")) return nullptr;
  return malloc(n);
}
static uint32_t millis(){return 0xfffffa00u+now+which*987654u+(now*which)/80000;}
static void esp_fill_random(uint8_t* p,unsigned n){memset(p,which+1,n);}
struct TestRadio {
  float freqMHz=915,bandwidthKhz=125;
  int spreadingFactor=10,codingRate=3,preambleLengthLoRa=16;
  unsigned flags=0,len=0,end=0,ready=0;
  bool directTx=false;
  uint8_t buf[240]{};
  bool rx=false;
  int setFrequency(float x){freqMHz=x;return 0;}
  int setBandwidth(float x){bandwidthKhz=x;return 0;}
  int setSpreadingFactor(int x){spreadingFactor=x;return 0;}
  int setCodingRate(int x){codingRate=x-4;return 0;}
  int setPreambleLength(int x){preambleLengthLoRa=x;return 0;}
  int standby(){rx=false;return 0;}
  int startReceive(){rx=true;return 0;}
  int finishTransmit(){directTx=false;return 0;}
  int setCRC(int){return 0;}
  void clearPacketReceivedAction(){}
  void setPacketReceivedAction(void(*)()){}
  int clearIrqFlags(int){flags=0;return 0;}
  unsigned getIrqFlags(){return flags;}
  unsigned getPacketLength(){return len;}
  int readData(uint8_t* p,unsigned n){ready=0;memcpy(p,buf,n);return 0;}
  int getRSSI(){return -83;}
  int getSNR(){return 9;}
  unsigned getTimeOnAir(unsigned size) {
    // SX126x LoRa, explicit header, CRC, preamble 12, coding rate 4/5.
    unsigned sf=spreadingFactor;
    unsigned bits=8*size+16-4*sf+(sf<7 ? 20 : 28);
    unsigned symbols=12+8+5*((bits+4*sf-1)/(4*sf));
    return ((4*symbols+(sf<7 ? 25 : 17))*(1u<<sf)*250u)/unsigned(bandwidthKhz);
  }
  int startTransmit(const uint8_t* p,unsigned n){
    if (p[0]=='L' && p[1]=='O') {
      uint8_t reply[LOTA_FRAME_MAX];
      assert(which==hops && freqMHz==912);
      if (targetRadio.sf!=7 && now-lastActivity>=10000) {
        ++fallbacks; targetRadio.sf=7; targetRadio.bw=5;
      }
      directTx=true;
      len=0;
      if (spreadingFactor==targetRadio.sf && bandwidthKhz==(targetRadio.bw==5 ? 250 : 500)) {
        len=lota_receive(&targetRadio,p,n,reply);
        if (len) lastActivity=now;
        if (p[3]==LOTA_CONFIG) ++configs;
        if (p[3]==LOTA_STATUS) ++statusFrames;
        if (p[3]==LOTA_DATA && !firstWrite) firstWrite=now;
        // Lose a durable DATA receipt right after the first ring wrap.
        if (p[3]==LOTA_DATA && targetRadio.next>=8400 && !acksLost) {
          ++acksLost; len=0;
        }
      }
      ready=len ? now+(getTimeOnAir(n)+getTimeOnAir(len))/1000+8 : 0;
      assert(len<=sizeof(buf)); memcpy(buf,reply,len); flags=1; return 0;
    }
    assert(!end && n<=240);
    memcpy(buf,p,n);len=n;end=now+(getTimeOnAir(n)+999)/1000+1;return 0;
  }
} radio,hw[11];
static int digitalRead(int) { return radio.directTx || (radio.ready && now>=radio.ready); }
struct Board {
  void onBeforeTransmit(){}
  void onAfterTransmit(){}
  bool hsmIdle(){return true;}
  bool hsmDetach(){return true;}
  bool hsmResume(){return true;}
} board,radio_driver;
using SX1262=TestRadio;
#include "../meshcore/Controller.h"
using namespace hsm::live;
struct Site { TransferCLI app; hsm::Ownership own; uint8_t id[32]{}; };
static Site site[11];
static std::string cmd(unsigned i,const std::string& text){
  which=i; radio=hw[i];
  char reply[160]{};
  assert(site[i].app.command(("hsm "+text).c_str(),reply,site[i].own,site[i].id,nullptr,false));
  return reply;
}
static void advance(unsigned until,int fault) {
  bool dropped=false;
  for(;now<until;now++) {
    for(unsigned i=0;i<=hops;i++) {
      auto& t=hw[i];
      if(!t.end || t.end!=now)continue;
      t.end=0;t.flags=1;
      if (lossEvery && (t.buf[0]&31)==hsm::Data && ++attempts%lossEvery==0) {
        ++lost; continue;
      }
      if(fault==2 && !dropped && (t.buf[0]&31)==hsm::Ack && now>(hops>5 ? 31000u : 11000u)) { dropped=true; continue; }
      for(unsigned j=0;j<=hops;j++){
        auto& r=hw[j];
        if(!r.rx || r.freqMHz!=t.freqMHz || r.bandwidthKhz!=t.bandwidthKhz ||
           r.spreadingFactor!=t.spreadingFactor)continue;
        r.rx=false;r.flags=2;r.len=t.len;memcpy(r.buf,t.buf,t.len);
      }
    }
    unsigned active=0;
    for(unsigned i=0;i<=hops;i++) {
      which=i;radio=hw[i];irq=false;
      if(radio.flags)doneIRQ();
      if(now==4000 && fault==3)assert(cmd(i,"cancel")=="OK");
      auto& s=site[i];s.app.tick(s.own,false,true,0,24);
      if(s.app.busy())++active;
      radio.flags=0;hw[i]=radio;
    }
    if(!active && fault!=4)break;
  }
}
static void run(unsigned count,unsigned mode,bool reverse,int fault) {
  hops=count; now=0;
  unsigned src=reverse?hops:0,dst=hops-src;
  uint8_t object[1601],digest[32];
  for(unsigned i=0;i<sizeof(object);i++)object[i]=i*17;
  SHA256 hash;hash.update(object,sizeof(object)); hash.finalize(digest,32);
  char buf[140];hex(buf,digest,32);
  std::string d=buf,challenge[11];
  for(unsigned i=0;i<=hops;i++){
    site[i]=Site(); hw[i]=TestRadio();
    assert(cmd(i,"start")=="ERR hsm");
    snprintf(buf,sizeof(buf),"plan 777 %u %u %u %u 1601 180 912000000 %s",i,hops,mode,
             unsigned(reverse),mode==3?"917000000 922000000":"0 0");
    auto r=cmd(i,buf);
    assert(r.substr(0,6)=="READY ");challenge[i]=r.substr(6);
    assert(cmd(i,"digest "+d)=="OK");
  }
  for(unsigned i=0;i<hops;i++) {
    std::string k(64,'a'+i%6);
    assert(cmd(i,"key 1 "+challenge[i+1]+" "+k)=="OK");
    if(fault==1 && i==0)k[1]='0';
    assert(cmd(i+1,"key 0 "+challenge[i]+" "+k)=="OK");
  }
  for(unsigned i=0;i<sizeof(object);i+=48) {
    hex(buf,object+i,std::min<unsigned>(48,sizeof(object)-i));
    assert(cmd(src,"put "+std::to_string(i)+" "+buf)=="OK");
  }
  for(unsigned i=0;i<=hops;i++) assert(cmd(i,"start")=="OK");
  advance(190000,fault);
  for(unsigned i=0;i<=hops;i++) {
    auto state=cmd(i,"state");
    if(state.find("HSM done ")!=0 && (fault==0 || fault==2)) {
      for(unsigned j=0;j<=hops;j++)fprintf(stderr,"%u %s\n",now,cmd(j,"state").c_str());
      assert(false);
    }
    assert(!site[i].own.held() && !site[i].own.reserved());
    assert(hw[i].freqMHz==915 && hw[i].spreadingFactor==10 && hw[i].codingRate==3 &&
           hw[i].preambleLengthLoRa==16 && hw[i].bandwidthKhz==125);
  }
  if(fault==1 || fault==3)assert(cmd(dst,"read 0")=="ERR hsm");
  else for(unsigned i=0;i<sizeof(object);i+=48) {
    hex(buf,object+i,std::min<unsigned>(48,sizeof(object)-i));
    assert(cmd(dst,"read "+std::to_string(i))==std::string("DATA ")+buf);
  }
  printf("PASS board path hops=%u mode=%u reverse=%u fault=%d elapsed=%u ms\n",
         hops,mode,unsigned(reverse),fault,now);
}
#include "routing.h"
#include "onboard.h"
int main(){
  if (getenv("HSM_BENCH_HOPS")) {
    benchHops=atoi(getenv("HSM_BENCH_HOPS"));
    assert(benchHops>=1 && benchHops<=10);
    if (getenv("HSM_LOSS_EVERY")) lossEvery=atoi(getenv("HSM_LOSS_EVERY"));
    onboard();
    return 0;
  }
  temporaryPolicy(); routing(); onboard(); onboard(true); onboard(true,true);
  benchHops=3;
  for (auto trial:{Trial::Legacy,Trial::Denied,Trial::Cancel,Trial::Shorter})
    onboard(false,false,trial);
  benchHops=1; onboard(true,false,Trial::Provision);
  // Lose every DATA packet. Valid control sweeps alone cannot renew.
  benchHops=3; lossEvery=1; stall=true; onboard();
  benchHops=lossEvery=attempts=lost=0; stall=false;
  run(10,1,true,0);run(10,3,false,2);
  run(1,1,false,0);run(5,1,true,0);run(5,3,false,2);run(3,3,true,0);
  run(2,1,false,1);run(3,3,true,3);
}
