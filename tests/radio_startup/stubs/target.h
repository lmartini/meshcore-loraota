#pragma once
#include <Arduino.h>
#include <stdexcept>
#define RADIO_CLASS FakeRadio
#define RADIOLIB_ERR_NONE 0
class SX1262 {};
class FakeRadio : public SX1262 {
public:
  int sleep_result=0;
  unsigned sleep_calls=0;
  int sleep(bool warm) { assert(!warm); ++sleep_calls; return sleep_result; }
};
extern FakeRadio radio;
struct FakeBoard {
  std::vector<uint16_t> readings;
  unsigned reads=0;
  bool deferred=false, powered=false;
  void beginForRadioStartup() { deferred=true; }
#ifdef EBYTE_E22_900M33S
  void holdRadioReset() { digitalWrite(P_LORA_RESET, LOW); }
  void begin() { holdRadioReset(); }
#else
  void begin() { assert(false); }
#endif
  void setRadioStartupPower(bool on) { powered=on; }
  uint16_t getBattMilliVolts() {
    if (reads == readings.size()) throw std::runtime_error("end scenario");
    return readings[reads++];
  }
};
extern FakeBoard board;
struct WatchdogMock { unsigned calls=0; void loop() { ++calls; } };
extern WatchdogMock external_watchdog;
bool radio_init();
