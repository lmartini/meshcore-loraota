#pragma once
#if defined(ESP32) && defined(Vision_Master_E290)
#include <stddef.h>
namespace e290_battery {
void beforeBoardBegin();
void poll();
#ifdef E290_REPEATER
bool confirming();
#ifdef HSM_REPEATER
bool hsmHealthy();
#endif
#endif
void radioFailed();
bool command(const char* text, char* reply, size_t capacity);
}
#endif
