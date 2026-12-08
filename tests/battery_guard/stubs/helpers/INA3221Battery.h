#pragma once
#include <stdint.h>
namespace ina3221_battery {
extern bool available;
extern uint16_t millivolts;
extern unsigned reads;
inline bool read(uint8_t,uint8_t,uint16_t& mv){++reads;mv=millivolts;return available;}
}
