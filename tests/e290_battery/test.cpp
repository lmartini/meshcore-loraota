#include <cassert>
#include <cstdio>
#include "e290_battery/Guard.h"
#include "e290_battery/Recovery.h"
uint32_t fake_ms=0;
MockSerial Serial;
namespace mock_nvs {
std::map<std::string,std::vector<uint8_t>> records;
bool fail_write=false, corrupt_write=false;
}
int main() {
 mesh::MainBoard board;
 E290BatteryGuard g(board);assert(!g.begin());
 assert(g.settings().shutdown_mv==3000 && g.settings().check_seconds==300);
 char reply[160];
 assert(!g.handleCommand("batteryXYZ",reply));
 assert(g.handleCommand("battery status",reply));assert(strstr(reply,"recover=3800"));
 assert(g.handleCommand("battery.shutdown 3100",reply));assert(strstr(reply,"saved"));
 assert(g.handleCommand("battery.check.interval 60",reply));assert(strstr(reply,"saved"));
 E290BatteryGuard reboot(board);assert(reboot.begin());assert(reboot.settings().shutdown_mv==3100);
 // Reject malformed, overflowing and inconsistent configuration.
 const char* invalid[]={"battery.shutdown 68536","battery.warn 2000","battery.recover 3200","battery.check.interval 0","battery.recovery.delay 7201","battery.shutdown -1","battery.protect yes"};
 for(auto cmd:invalid){assert(g.handleCommand(cmd,reply));assert(strstr(reply,"ERR"));}
 mock_nvs::fail_write=true;g.handleCommand("battery.shutdown 3050",reply);
 assert(strstr(reply,"ERR") && g.settings().shutdown_mv==3100);mock_nvs::fail_write=false;
 mock_nvs::corrupt_write=true;g.handleCommand("battery.shutdown 3050",reply);
 assert(strstr(reply,"ERR") && g.settings().shutdown_mv==3100);mock_nvs::corrupt_write=false;
 E290BatteryGuard fallback(board);assert(fallback.begin());assert(fallback.settings().shutdown_mv==3100);
 // No early checks; three low readings >=250ms apart without blocking.
 board.mv=2999;board.reads=0;fake_ms=59999;assert(!g.poll() && board.reads==0);
 fake_ms=60000;assert(!g.poll() && board.reads==1);assert(fake_ms==60000);
 fake_ms=60249;assert(!g.poll() && board.reads==1);
 fake_ms=60250;assert(!g.poll() && board.reads==2);
 fake_ms=60500;assert(g.poll() && board.reads==3);
 // A healthy or invalid confirming sample cancels shutdown.
 fake_ms+=60000;assert(!g.poll());board.mv=3200;fake_ms+=250;assert(!g.poll());
 board.mv=2999;fake_ms+=60000;assert(!g.poll());board.mv=0;fake_ms+=250;assert(!g.poll());
 board.mv=6000;fake_ms+=60000;assert(!g.poll());
 // Disabled runtime protection and reset command persist; interval survives wrap.
 g.handleCommand("battery.protect off",reply);board.mv=2900;fake_ms+=60000;assert(!g.poll());
 g.handleCommand("battery reset",reply);assert(g.settings().check_seconds==300);
 fake_ms=0xffffff00u;g.begin();board.reads=0;fake_ms+=300000;assert(!g.poll() && board.reads==1);
 fake_ms+=250;assert(!g.poll());fake_ms+=250;assert(g.poll());
 // Recovery requires the full stable delay; a dip or non-timer reset restarts it.
 e290_battery::Recovery r{};assert(!r.active());r.start();assert(r.active());
 assert(!r.sample(3800,3800,600,false));
 for(int i=0;i<19;i++) assert(!r.sample(3800,3800,600,true));
 assert(r.sample(3800,3800,600,true));
 assert(!r.sample(3799,3800,600,true) && r.held_seconds==0);
 assert(!r.sample(4000,3800,600,true) && r.held_seconds==0);
 assert(!r.sample(4000,3800,600,true) && r.held_seconds==30);
 assert(!r.sample(4000,3800,600,false) && r.held_seconds==0);
 assert(!r.sample(6000,3800,600,true));assert(r.sample(4000,3800,0,true));
 r.clear();assert(!r.active());
 puts("PASS: settings, readback/corruption fallback, validation, nonblocking three-sample cutoff, invalid ADC, disable/reset, millis wrap, recovery hysteresis/delay/reset");
}
