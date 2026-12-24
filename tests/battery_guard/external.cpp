#include <cstdio>
#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <memory>
#include "Arduino.h"
#define POWER_RESETREAS_SREQ_Msk (1UL << 2)
uint32_t g_nrf52_reset_reason=0;
uint32_t fake_ms=0;
TickType_t fake_ticks=0;
void (*wake_hook)()=nullptr;
MockSerial Serial;
enum {FILE_O_READ=1, FILE_O_WRITE=2};
struct File {
 std::vector<uint8_t>* buf=nullptr;
 int mode=0;
 File() = default;
 File(std::vector<uint8_t>* b,int m) : buf(b),mode(m) {}
 size_t size() const {return buf?buf->size():0;}
 int read(void* dest, size_t n) {if(!buf||buf->size()<n)return -1; memcpy(dest, buf->data(),n);return (int)n;}
 size_t write(const uint8_t* data,size_t n) {if(!buf||mode!=FILE_O_WRITE)return 0;buf->assign(data,data+n);return n;}
 void close() {}
 explicit operator bool() const {return buf!=nullptr;}
};
struct FILESYSTEM {
 std::map<std::string,std::vector<uint8_t>> files;
 bool exists(const char* path) const {return files.count(path)>0;}
 bool remove(const char* path) {return files.erase(path)>0;}
 File open(const char* path,int mode){if(mode==FILE_O_READ){auto it=files.find(path);return it==files.end()?File{}:File{&it->second,mode};} return File{&files[path],mode};}
};

#define NRF52_PLATFORM
#define NRF52_POWER_MANAGEMENT
#define RUNTIME_BATTERY_PROTECTION
#include "helpers/RuntimeBatteryGuard.h"
Wdt watchdog;
unsigned resets=0;
namespace ina3221_battery {bool available=false;uint16_t millivolts=4000;unsigned reads=0;}
static unsigned wakes=0;
void forbidWait(){assert(false && "unexpected battery wait");}
void feed(){}
static NRF52Board* wakeBoard=nullptr;
void cpuRise(){assert(++wakes<5);wakeBoard->batt=4000;}
void inaRise(){assert(++wakes<5);ina3221_battery::millivolts=4000;}
void command(RuntimeBatteryGuard& g,const char* cmd){char reply[160];assert(g.handleCommand(cmd,reply));assert(!strncmp(reply,"OK",2));}
int main(){
 NRF52Board board;FILESYSTEM fs;RuntimeBatteryGuard g(board);char reply[160];g.begin(&fs);
#ifdef EBYTE_E22_900M33S
 // With a boosted supply, software reset is not evidence of a low cell.
 {
  FILESYSTEM saved;
  RuntimeBatteryGuard setup(board);setup.begin(&saved);
  command(setup,"battery.protect on");
  command(setup,"battery.recover 3400");
  command(setup,"battery.recovery.delay 2");
  g_nrf52_reset_reason=POWER_RESETREAS_SREQ_Msk;
  RuntimeBatteryGuard rebooted(board);assert(rebooted.begin(&saved));
  ina3221_battery::available=true;
  for(uint16_t mv:{3000,3200,3392,3728}){
   ina3221_battery::millivolts=mv;wake_hook=forbidWait;
   rebooted.beforeRadio(feed);assert(!saved.exists("/batlock.bin"));
  }
  // A short brownout on the first conversion must not create a lock.
  ina3221_battery::millivolts=0;wakes=0;wake_hook=inaRise;
  rebooted.beforeRadio(feed);assert(wakes==1 && !saved.exists("/batlock.bin"));
  // A persistent low cell must latch before waiting for recovery.
  ina3221_battery::millivolts=2960;wakes=0;
  wake_hook=[](){assert(++wakes<8);if(wakes==3)ina3221_battery::millivolts=3728;};
  rebooted.beforeRadio(feed);assert(wakes==5 && !saved.exists("/batlock.bin"));
  // A real saved lock still requires the full hold, even after software reset.
  saved.files["/batlock.bin"]={1};wakes=0;wake_hook=inaRise;
  RuntimeBatteryGuard locked(board);assert(locked.begin(&saved));
  locked.beforeRadio(feed);assert(wakes==2 && !saved.exists("/batlock.bin"));
  // With a cold boot the original recovery threshold still applies.
  g_nrf52_reset_reason=0;ina3221_battery::millivolts=3200;wakes=0;
  locked.beforeRadio(feed);assert(wakes==3 && !saved.exists("/batlock.bin"));
  assert(board.reads==0);
 }
 assert(g.settings().enabled==0);
 // Fresh/default-off devices boot on any reading, even with a stale lock.
 for(bool present:{false,true})for(uint16_t mv:{0,2500,3400,4000,5000}){
  ina3221_battery::available=present;ina3221_battery::millivolts=mv;
  fs.files["/batlock.bin"]={1};board.shutdown=SHUTDOWN_REASON_LOW_VOLTAGE;
  wake_hook=forbidWait;int oldReads=board.reads;
  g.beforeRadio(feed);g.waitForRecovery(feed);fake_ms+=301000;g.poll();
  assert(resets==0 && board.reads==oldReads && board.shutdown_calls==0);
 }
 assert(Serial.output.find("WARNING INA3221 CH2")!=std::string::npos);
 command(g,"battery.protect on");command(g,"battery.recovery.delay 0");
 RuntimeBatteryGuard restored(board);assert(restored.begin(&fs));assert(restored.settings().enabled==1);
 // Even enabled protection does not lock out on missing/invalid INA.
 for(bool present:{false,true}){
  ina3221_battery::available=present;ina3221_battery::millivolts=5000;
  restored.waitForRecovery(feed);fake_ms+=301000;restored.poll();assert(resets==0);
 }
 assert(!restored.usingCPUFallback() && board.reads==0);
 // Enabled + valid low cell DOES wait, then clears the persisted lock on recovery.
 ina3221_battery::available=true;ina3221_battery::millivolts=2500;wake_hook=inaRise;wakes=0;
 restored.waitForRecovery(feed);assert(wakes==1 && !fs.exists("/batlock.bin"));
 // Valid low voltage at runtime triggers the normal recovery reset.
 ina3221_battery::millivolts=2500;fake_ms+=301000;restored.poll();assert(resets==1 && fs.exists("/batlock.bin"));
 ina3221_battery::available=false;wake_hook=forbidWait;restored.waitForRecovery(feed);assert(resets==1);
 command(restored,"battery.protect off");
 RuntimeBatteryGuard off(board);assert(off.begin(&fs));assert(off.settings().enabled==0);
 ina3221_battery::available=true;ina3221_battery::millivolts=2500;off.waitForRecovery(feed);fake_ms+=301000;off.poll();assert(resets==1);
 RuntimeBatteryGuard noFlash(board);assert(!noFlash.begin(nullptr));noFlash.waitForRecovery(feed);assert(resets==1);
 assert(restored.handleCommand("battery status",reply));assert(strstr(reply,"enabled=0"));
 puts("PASS E22: default OFF; CLI ON protects valid low voltage and persists; missing INA warns without blocking")
 ;
#else
 command(g,"battery.source ina3221 2 0x40");command(g,"battery.recovery.delay 0");
 wake_hook=forbidWait;ina3221_battery::available=false;
 g.waitForRecovery(feed);assert(g.usingCPUFallback());assert(!fs.exists("/batlock.bin"));
 fs.files["/batlock.bin"]={1};g.waitForRecovery(feed);assert(fs.exists("/batlock.bin"));
 fake_ms+=301000;g.poll();assert(resets==0);
 board.batt=3200;wakeBoard=&board;wakes=0;wake_hook=cpuRise;g.waitForRecovery(feed);assert(wakes==1);
 ina3221_battery::available=true;ina3221_battery::millivolts=2500;wakes=0;wake_hook=inaRise;
 g.waitForRecovery(feed);assert(wakes==1 && !fs.exists("/batlock.bin"));
 ina3221_battery::millivolts=2500;fake_ms+=301000;g.poll();assert(resets==1 && fs.exists("/batlock.bin"));
 ina3221_battery::available=false;board.batt=4000;wake_hook=forbidWait;g.waitForRecovery(feed);assert(resets==1);
 assert(g.handleCommand("battery status",reply));assert(strstr(reply,"source=cpu-fallback"));
 puts("PASS non-E22: missing INA uses CPU; genuine low external battery retains persistent recovery");
#endif
}
