#pragma once
#include <cstdint>
#define SHUTDOWN_REASON_LOW_VOLTAGE 0x4C
struct NRF52Board {
 uint16_t batt=4000;
 bool usb=false;
 uint8_t shutdown=0;
 int shutdown_calls=0;
 int reads=0;
 uint16_t getBattMilliVolts() {++reads; return batt;}
 bool isExternalPowered() {return usb;}
 uint8_t getShutdownReason() const {return shutdown;}
 void shutdownForLowBattery() {++shutdown_calls; shutdown=SHUTDOWN_REASON_LOW_VOLTAGE;}
};
