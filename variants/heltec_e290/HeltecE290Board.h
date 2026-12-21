#pragma once

#include <Arduino.h>
#include <helpers/RefCountedDigitalPin.h>
#include <helpers/ESP32Board.h>
#ifdef E290_REPEATER
#include <helpers/esp32/LoraOTA.h>
#endif

class HeltecE290Board : public ESP32Board {

public:
  RefCountedDigitalPin periph_power;

  HeltecE290Board() : periph_power(PIN_VEXT_EN, PIN_VEXT_EN_ACTIVE) { }

  void begin();
#ifdef E290_REPEATER
  bool handleCommand(const char* command, uint32_t, char* reply) override {
    return esp32_lora_ota::handleCommand(command, reply);
  }
  void onBootComplete() override { esp32_lora_ota::bootComplete(); }
  void loop() override { esp32_lora_ota::loop(); }
  void onBeforeTransmit() override {
    esp32_lora_ota::transmitting(true);
    ESP32Board::onBeforeTransmit();
  }
  void onAfterTransmit() override {
    ESP32Board::onAfterTransmit();
    esp32_lora_ota::transmitting(false);
  }
#endif
  uint16_t getBattMilliVolts() override;
  const char* getManufacturerName() const override ;

};
