#pragma once
#include <helpers/XiaoGroveRelay.h>

#include <Arduino.h>
#include <helpers/ESP32Board.h>

class XiaoS3WIOBoard : public ESP32Board {
public:
  XiaoS3WIOBoard() { }

  void begin() {
#if defined(SEEED_XIAO_S3) && defined(XIAO_S3_GROVE_RELAY)
    // Establish OFF before radio startup/retry and filesystem initialization.
    xiao_grove_relay::begin();
#endif
    ESP32Board::begin();
  }

  const char* getManufacturerName() const override {
    return "Xiao S3 WIO";
  }

};
