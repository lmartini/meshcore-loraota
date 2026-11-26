// SPDX-License-Identifier: MIT
#pragma once
#include "Protocol.h"
#include <Arduino.h>
#include <RadioLib.h>
namespace lora_sender {
class RawRadio:public Transport {
  SPIClass spi_;
  Module module_;
  SX1262 radio_;
  bool ready_=false;
public:
  RawRadio():spi_(FSPI),module_(8,14,12,13,spi_),radio_(&module_) {}
  bool begin(uint32_t frequency);
  void stop() { if(ready_) radio_.standby(); }
  bool send(const uint8_t* data,size_t length) override;
  int receive(uint8_t* data,size_t capacity) override;
  uint32_t now() const override { return millis(); }
};
}
