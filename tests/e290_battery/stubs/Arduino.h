#pragma once
#include <stdint.h>
extern uint32_t fake_ms;
inline uint32_t millis() { return fake_ms; }
struct MockSerial { void println(const char*) {} template<class... T> void printf(const char*,T...) {} };
extern MockSerial Serial;
