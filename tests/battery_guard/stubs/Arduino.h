#pragma once
#include <stdint.h>
#include <cstddef>
#include <cstdio>
#include <string>
extern uint32_t fake_ms;
inline uint32_t millis(){return fake_ms;}
inline void delay(uint32_t ms){fake_ms+=ms;}
using TickType_t=uint32_t;
extern TickType_t fake_ticks;
extern void (*wake_hook)();
#define pdMS_TO_TICKS(x) ((TickType_t)((TickType_t)(x) * (TickType_t)1024) / 1000)
inline TickType_t xTaskGetTickCount(){return fake_ticks;}
inline void vTaskDelay(TickType_t t){fake_ticks+=t;fake_ms+=(uint32_t)((uint64_t)t*1000/1024);if(wake_hook)wake_hook();}
struct MockSerial{
 std::string output;
 template<class... A> void printf(const char* fmt,A...args){char b[256];snprintf(b,sizeof b,fmt,args...);output+=b;}
 void println(const char* s){output+=s;output+='\n';}
 int available(){return 0;} int read(){return -1;}
};
extern MockSerial Serial;
struct Wdt {uint32_t RUNSTATUS=0,RREN=0,RR[8]={};};
extern Wdt watchdog;
#define NRF_WDT (&watchdog)
#define WDT_RR_RR_Reload 0x6e524635
extern unsigned resets;
inline void NVIC_SystemReset(){++resets;}
