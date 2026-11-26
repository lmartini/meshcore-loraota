#pragma once
#include <Arduino.h>
#include <Wire.h>

// Serialized with environment telemetry in the server's main task. No cached
// telemetry value is used: battery decisions require a fresh bus conversion.
namespace ina3221_battery {
inline bool regRead(uint8_t address, uint8_t reg, uint16_t& value) {
  Wire.beginTransmission(address);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(address, (uint8_t)2) != 2) return false;
  value = ((uint16_t)Wire.read() << 8);
  value |= (uint8_t)Wire.read();
  return true;
}
inline bool regWrite(uint8_t address, uint8_t reg, uint16_t value) {
  Wire.beginTransmission(address);
  Wire.write(reg); Wire.write((uint8_t)(value >> 8)); Wire.write((uint8_t)value);
  return Wire.endTransmission() == 0;
}
inline bool read(uint8_t address, uint8_t channel, uint16_t& mv) {
  if (channel < 1 || channel > 3 || address < 0x40 || address > 0x43) return false;
  uint16_t manufacturer, die, saved, flags = 0, raw = 0;
  if (!regRead(address, 0xFE, manufacturer) || manufacturer != 0x5449 ||
      !regRead(address, 0xFF, die) || die != 0x3220 || !regRead(address, 0, saved)) return false;
  // All three channels, one sample, 1.1ms bus/shunt, single-shot. Keeps all
  // telemetry channel registers fresh. Configuration restored on every exit.
  bool ok = regWrite(address, 0, 0x7123);
  bool ready = false;
  for (unsigned i = 0; ok && i < 25; ++i) {
    delay(2);
    ok = regRead(address, 0x0F, flags);
    if (ok && (flags & 1)) { ready = true; break; }
  }
  ok = ok && ready && regRead(address, (uint8_t)(2 * channel), raw);
  const bool restored = regWrite(address, 0, saved & 0x7FFF); // never replay RESET
  // Signed bus register, 8mV/LSB in bits 14:3. Zero is a valid empty battery.
  if (!ok || !restored || (raw & 0x8000)) return false;
  mv = (raw >> 3) * 8;
  return mv <= 26000;
}
} // namespace ina3221_battery
