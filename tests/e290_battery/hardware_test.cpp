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
namespace companion_ota {void prepareBatterySleep(){events.push_back("ota");}}
template<class F> void expectSleep(F f,uint32_t sec){bool slept=false;try{f();}catch(Sleeping&){slept=true;}assert(slept && sleep_us==uint64_t(sec)*1000000);}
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
 command("battery reset",reply,sizeof(reply));radio.sleep_result=-1;board.mv=2999;
 fake_ms+=300000;poll();fake_ms+=250;poll();fake_ms+=250;expectSleep(poll,30);
 assert(levels[12]==LOW);
 // Failed radio initialization sleeps instead of an endless halt.
 events.clear();expectSleep(radioFailed,1800);assert(events.empty());
 puts("PASS: E290 hardware adapter with mocked SDK: boot boundary, retained GPIOs, recovery, OTA/USB/network shutdown order, reset latch, disabled-runtime boot gate, radio-failure backoff");
}
