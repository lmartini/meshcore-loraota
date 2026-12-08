#pragma once
#include <helpers/XiaoGroveRelay.h>

#include <Arduino.h>
#include <helpers/ESP32Board.h>
#ifdef MESHCORE_ESP32_LORA_OTA
#include <helpers/esp32/LoraOTA.h>
#endif

class XiaoS3WIOBoard : public ESP32Board {
public:
  XiaoS3WIOBoard() { }
#ifdef MESHCORE_ESP32_LORA_OTA
  bool handleCommand(const char* command, uint32_t timestamp, char* reply) override {
    (void)timestamp; return esp32_lora_ota::handleCommand(command,reply);
  }
  void onBootComplete() override { esp32_lora_ota::bootComplete(); }
  void loop() override { esp32_lora_ota::loop(); }
  void onBeforeTransmit() override { esp32_lora_ota::transmitting(true); }
  void onAfterTransmit() override { esp32_lora_ota::transmitting(false); }
#endif

  void begin() {
    ESP32Board::begin();
  }

  const char* getManufacturerName() const override {
    return "Xiao S3 WIO";
  }

#if defined(SEEED_XIAO_S3) && defined(XIAO_S3_GROVE_RELAY)
  void begin() {
    // Establish OFF before radio startup/retry and filesystem initialization.
    xiao_grove_relay::begin();
    ESP32Board::begin();
  }
#endif
};
