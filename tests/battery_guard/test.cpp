#include <cstdio>
#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <memory>
#include "Arduino.h"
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
Wdt watchdog; unsigned resets=0;
namespace ina3221_battery {bool available=false;uint16_t millivolts=4000;unsigned reads=0;}
int fed=0;
void feed(){++fed;}
NRF52Board* recovering_board=nullptr;
unsigned wakes=0;
enum Scenario {Stable, AttachUSB, Dip, Invalid, LateRise, Jitter};
Scenario scenario=Stable;
void recoveryWake(){
 ++wakes;
 assert(wakes<10000); // Catch a stuck recovery loop rather than hang the test.
 assert(recovering_board->reads==int(wakes)); // One ADC read per iteration.
 if(scenario==AttachUSB && wakes==7) recovering_board->usb=true;
 if(scenario==Dip) recovering_board->batt=wakes==300 ? 3799 : 3800;
 if(scenario==Invalid) recovering_board->batt=wakes==300 ? 5001 : 3800;
 if(scenario==LateRise && wakes==9) recovering_board->batt=3800;
 if(scenario==Jitter) {
   // Delayed scheduling must not miss an exact sampling/hold deadline.
   fake_ticks+=137;
   fake_ms+=133;
 }
}
void recoveryTests(){
 for(Scenario selected : {Stable, AttachUSB, Dip, Invalid, LateRise, Jitter}) {
  NRF52Board b; FILESYSTEM fs; RuntimeBatteryGuard g(b);
  g.begin(&fs); b.shutdown=SHUTDOWN_REASON_LOW_VOLTAGE;
  b.batt=selected==LateRise ? 3700 : 3800;
  recovering_board=&b; scenario=selected; wakes=0; fed=0;
  fake_ticks=12345; fake_ms=71;
  const TickType_t start=fake_ticks;
  wake_hook=recoveryWake;
  g.waitForRecovery(feed);
  wake_hook=nullptr;
  assert(b.reads==int(wakes+1) && fed==int(wakes+1));
  const TickType_t elapsed=TickType_t(fake_ticks-start);
  if(selected==AttachUSB) assert(wakes==7 && elapsed==pdMS_TO_TICKS(7000));
  else if(selected==Dip || selected==Invalid) assert(wakes==901);
  else if(selected==LateRise) assert(wakes==609);
  else if(selected==Jitter) {
   assert(elapsed>=pdMS_TO_TICKS(600000));
   assert(elapsed<pdMS_TO_TICKS(600000)+pdMS_TO_TICKS(1000)+137);
  } else assert(wakes==600);
 }
 // Native 1024-Hz tick rollover during the hold, independent of millis().
 NRF52Board b; FILESYSTEM fs; RuntimeBatteryGuard g(b); g.begin(&fs);
 b.shutdown=SHUTDOWN_REASON_LOW_VOLTAGE; b.batt=3800;
 recovering_board=&b; scenario=Stable; wakes=0;
 fake_ticks=UINT32_MAX-pdMS_TO_TICKS(300000); fake_ms=UINT32_MAX-500;
 TickType_t start=fake_ticks;
 wake_hook=recoveryWake; g.waitForRecovery(feed); wake_hook=nullptr;
 assert(TickType_t(fake_ticks-start)==pdMS_TO_TICKS(600000));
 assert(wakes==600 && b.reads==601);
 // Zero hold still checks voltage on the first iteration, without sleeping.
 char reply[160]{};
 assert(g.handleCommand("battery.recovery.delay 0",reply));
 b.reads=0; wakes=0;
 g.waitForRecovery(feed);
 assert(b.reads==1 && wakes==0);
 assert(g.handleCommand("battery.recovery.delay 7200",reply));
 assert(strstr(reply,"saved"));
 start=fake_ticks; b.reads=0; wakes=0;
 wake_hook=recoveryWake; g.waitForRecovery(feed); wake_hook=nullptr;
 assert(wakes==7200 && b.reads==7201);
 assert(TickType_t(fake_ticks-start)==7200UL*1024UL);
 puts("PASS: per-wake voltage, USB attached mid-hold, dip/invalid reset, late rise, scheduler jitter, tick wrap, zero/max hold");
}
int main(){
 NRF52Board board;
 FILESYSTEM fs;
 RuntimeBatteryGuard guard(board);
 assert(!guard.begin(&fs));
 assert(guard.settings().shutdown_mv==3000);
 assert(guard.settings().check_seconds==300);
 char reply[160]{};
 assert(guard.handleCommand("battery",reply));
 assert(strstr(reply,"off=3000") && strstr(reply,"check=300s"));
 assert(guard.handleCommand("battery.shutdown 3100",reply));
 assert(strstr(reply,"saved"));
 assert(guard.handleCommand("battery.recover 3800",reply));
 assert(guard.handleCommand("battery.check.interval 300",reply));
 assert(guard.handleCommand("battery.shutdown 68536",reply));
 assert(strstr(reply,"ERR"));
 RuntimeBatteryGuard reboot(board);
 assert(reboot.begin(&fs));
 assert(reboot.settings().shutdown_mv==3100);
 fake_ms=100;
 board.batt=3070; board.reads=0;
 reboot.poll(); assert(board.reads==0);
 fake_ms=300200;
 reboot.poll(); assert(board.shutdown_calls==1 && board.reads==3);
 assert(board.shutdown==SHUTDOWN_REASON_LOW_VOLTAGE);
 board.batt=3850; fed=0;
 RuntimeBatteryGuard recovery(board);
 assert(recovery.begin(&fs));
 uint32_t prior=fake_ms;
 recovery.waitForRecovery(feed);
 assert(fake_ms-prior>=600000 && fed>500);
 board.usb=true; prior=fake_ms;
 recovery.waitForRecovery(feed);
 assert(fake_ms==prior);
 assert(recovery.handleCommand("battery.protect off",reply));
 assert(recovery.settings().enabled==0);
 assert(recovery.handleCommand("battery reset",reply));
 assert(recovery.settings().shutdown_mv==3000);
 puts("PASS: defaults, persistent dual-slot settings, validation, 300s poll, low-voltage shutdown, 600s recovery, USB bypass, reset");
 recoveryTests();
}
