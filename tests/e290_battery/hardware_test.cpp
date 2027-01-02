#include <cassert>
#include <cstdio>
#include <algorithm>
#include "../../examples/companion_radio/E290BatteryProtection.cpp"
uint32_t fake_ms=0;
MockSerial Serial;
std::vector<std::string> events;
int levels[50]{};bool held[50]{},deep_hold=false;
int reset_reason=ESP_RST_POWERON,wake_cause=0;
uint64_t sleep_us=0;
mesh::MainBoard board;
MockRadio radio;MockDisplay display;MockSensors sensors;MockWire Wire;
namespace mock_nvs {std::map<std::string,std::vector<uint8_t>> records;bool fail_write=false,corrupt_write=false;}
namespace companion_ota {
bool panelBusy=false;
bool displayPending(){return panelBusy;}
void prepareBatterySleep(){events.push_back("ota");}
}
template<class F> void expectSleep(F f,uint32_t sec){bool slept=false;try{f();}catch(Sleeping&){slept=true;}assert(slept && sleep_us==uint64_t(sec)*1000000);}
#ifdef E290_REPEATER
int main(){
  using namespace e290_battery;
  using namespace ina3221_battery;
  char reply[128];
  auto cli=[&](const char* cmd,const char* match){
    assert(command(cmd,reply,sizeof(reply)) && strstr(reply,match));
  };
  board.mv=3900; beforeBoardBegin();
  cli("battery.source ina3221 4","ERR");
  cli("battery.source ina3221 2 0x42","saved");
  cli("battery.limits 2600 1800 2400","saved");
  cli("battery.recovery.delay 60","saved");
  cli("battery.check.interval 60","saved");
  cli("battery.source cpu","ERR"); // LTO limits unsuitable for CPU
  // Reload NVS with a disconnected CPU ADC. Only the selected INA is valid.
  board.mv=321;board.reads=0;beforeBoardBegin();
  cli("battery config","configured=ina3221 ch=2 addr=0x42 enabled=1 warn=2600 off=1800 recover=2400 check=60s delay=60s");
  cli("battery status","battery=2400mV source=ina3221");
  assert(board.reads==0);
  voltage=0;fake_ms+=60000;poll();assert(confirming());
  present=false;board.mv=2800;fake_ms+=250;poll();
  cli("battery status","source=cpu-fallback");
  present=true;fake_ms+=250;poll();fake_ms+=250;poll(); // new source, start over
  fake_ms+=250;expectSleep(poll,30);
  reset_reason=ESP_RST_DEEPSLEEP;wake_cause=ESP_SLEEP_WAKEUP_TIMER;
  board.mv=321;voltage=2392;expectSleep(beforeBoardBegin,30);
  voltage=2400;expectSleep(beforeBoardBegin,30);
  expectSleep(beforeBoardBegin,30);assert(recovery.held_seconds==30);
  present=false;expectSleep(beforeBoardBegin,30);assert(recovery.held_seconds==0);
  present=true;expectSleep(beforeBoardBegin,30);expectSleep(beforeBoardBegin,30);
  beforeBoardBegin();assert(!recovery.active());
  present=false;board.mv=3600;beforeBoardBegin();
  cli("battery status","source=cpu-fallback");
  present=true;cli("battery status","source=ina3221");
  cli("battery reset","saved");beforeBoardBegin();cli("battery config","configured=cpu");
  puts("PASS: E290 repeater NVS, INA-only LTO boot, missing sensor fallback, re-probe, cutoff and recovery");
}
#else
int main(){
 using namespace e290_battery;
 board.mv=4000;beforeBoardBegin();assert(!recovery.active());
 assert(mock_nvs::records["cfg0"].empty() && mock_nvs::records["cfg1"].empty());
 // The exact boot boundary is rejected before board/radio/display startup.
 board.mv=3300;expectSleep(beforeBoardBegin,30);assert(recovery.active());
 assert(held[12] && held[8] && held[18] && held[46] && deep_hold);
 assert(levels[12]==0 && levels[8]==1 && levels[18]==0 && levels[46]==0);
#ifdef HELTEC_E290_2W
 assert(held[17] && levels[17]==0);
#endif
 assert(events.empty());
 reset_reason=ESP_RST_DEEPSLEEP;wake_cause=ESP_SLEEP_WAKEUP_TIMER;
 board.mv=3799;expectSleep(beforeBoardBegin,30);
 board.mv=3800;expectSleep(beforeBoardBegin,30);assert(recovery.held_seconds==0);
 for(int i=0;i<19;++i)expectSleep(beforeBoardBegin,30);
 beforeBoardBegin();assert(!recovery.active() && !deep_hold);
 // OTA/USB and radios are stopped only for a confirmed runtime cutoff.
 events.clear();board.mv=2999;fake_ms+=300000;poll();fake_ms+=250;poll();
 assert(events.empty());fake_ms+=250;expectSleep(poll,30);
 const std::vector<std::string> expected={"ota","wifi","ble","bt_controller","irq","radio","display","wire"};
 assert(events==expected);assert(recovery.active());
 assert(levels[12]==HIGH); // successful cold sleep must not be reset away
 reset_reason=ESP_RST_DEEPSLEEP;wake_cause=ESP_SLEEP_WAKEUP_TIMER;
 board.mv=3500;expectSleep(beforeBoardBegin,30);assert(levels[12]==HIGH);
 // A reset cannot erase the retained low-battery latch; it restarts the hold.
 board.mv=3900;reset_reason=ESP_RST_SW;wake_cause=0;expectSleep(beforeBoardBegin,30);
 assert(recovery.active() && recovery.held_seconds==0);
 // Protection-off still has the fixed boot voltage gate.
 char reply[128];command("battery.protect off",reply,sizeof(reply));assert(strstr(reply,"saved"));
 beforeBoardBegin();assert(!recovery.active());board.mv=3300;expectSleep(beforeBoardBegin,30);
 // An unresponsive radio gets reset held low instead of a false sleep cookie.
 // A busy panel must not hold up emergency shutdown or race turnOff().
 events.clear();companion_ota::panelBusy=true;
 command("battery reset",reply,sizeof(reply));radio.sleep_result=-1;board.mv=2999;
 fake_ms+=300000;poll();fake_ms+=250;poll();fake_ms+=250;expectSleep(poll,30);
 assert(levels[12]==LOW && levels[18]==LOW);
 assert(std::find(events.begin(),events.end(),"display")==events.end());
 // Failed radio initialization sleeps instead of an endless halt.
 events.clear();expectSleep(radioFailed,1800);assert(events.empty());
 puts("PASS: E290 hardware adapter with mocked SDK: boot boundary, retained GPIOs, recovery, OTA/USB/network shutdown order, reset latch, disabled-runtime boot gate, radio-failure backoff");
}
#endif
