#pragma once
#include <stdint.h>
#include <cstddef>
#include <cstdarg>
extern uint32_t fake_ms;
inline uint32_t millis() {return fake_ms;}
inline void delay(uint32_t ms) {fake_ms+=ms;}
using TickType_t=uint32_t;
extern TickType_t fake_ticks;
extern void (*wake_hook)();
#define pdMS_TO_TICKS(x) ((TickType_t)((TickType_t)(x) * (TickType_t)1024) / 1000)
inline TickType_t xTaskGetTickCount() {return fake_ticks;}
inline void vTaskDelay(TickType_t t) {
 fake_ticks += t;
 fake_ms += (uint32_t)((uint64_t)t * 1000 / 1024);
 if (wake_hook) wake_hook();
}
struct MockSerial {template<class...A> void printf(const char*, A...) {}};
extern MockSerial Serial;
