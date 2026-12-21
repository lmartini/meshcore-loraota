#pragma once
namespace ina3221_battery {
static bool present=true;
static uint16_t voltage=2400;
inline bool read(uint8_t address, uint8_t channel, uint16_t& mv) {
  assert(address==0x42 && channel==2);
  mv=voltage;
  return present;
}
}
