#pragma once
#include <cstdint>
#include <cassert>
#include <vector>
#define LOW 0
#define HIGH 1
#define OUTPUT 1
#define P_LORA_RESET 42
#define WDT_RR_RR_Reload 0x6e524635
struct Wdt { uint32_t RUNSTATUS=1, RREN=0x81, RR[8]={}; };
extern Wdt watchdog;
#define NRF_WDT (&watchdog)
extern uint32_t fake_ms;
using TickType_t = uint32_t;
extern TickType_t fake_ticks;
#define pdMS_TO_TICKS(ms) ((TickType_t)(((uint64_t)(ms) * 1024) / 1000))
inline TickType_t xTaskGetTickCount() { return fake_ticks; }
extern uint64_t elapsed_ms;
extern std::vector<uint32_t> sleeps;
inline uint32_t millis() { return fake_ms; }
inline void delay(uint32_t ms) {
  assert(ms > 0 && ms <= 1000);
  assert(watchdog.RR[0] == WDT_RR_RR_Reload);
  assert(watchdog.RR[7] == WDT_RR_RR_Reload);
  assert(watchdog.RR[1] == 0);
  watchdog.RR[0] = watchdog.RR[7] = 0;
  fake_ms += ms; elapsed_ms += ms; sleeps.push_back(ms);
}
extern unsigned reset_low;
#ifdef EBYTE_E22_900M33S
extern bool radio_held;
inline void digitalWrite(int pin, int val) {
  assert(pin==P_LORA_RESET);
  radio_held = val==LOW;
  if (radio_held) ++reset_low;
}
#else
inline void digitalWrite(int pin, int val) { assert(pin==P_LORA_RESET); if(val==LOW) ++reset_low; }
#endif
inline void vTaskDelay(TickType_t ticks) {
  fake_ticks += ticks;
  delay((uint64_t)ticks * 1000 / 1024);
}
struct SerialMock {
  template<class... T> void printf(const char*, T...) {}
  void println(const char*) {}
};
extern SerialMock Serial;
struct SpiMock { unsigned stops=0; void end() { ++stops; } };
extern SpiMock SPI;
