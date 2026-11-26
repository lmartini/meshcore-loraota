#pragma once
#include "../stubs/Arduino.h"
#include <string>
#include <vector>
#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT 0
#define RTC_NOINIT_ATTR
extern std::vector<std::string> events;
extern int levels[50];
inline void digitalWrite(int p,int v){ levels[p]=v; }
inline void pinMode(int,int){}
inline void adcAttachPin(int){}
