#pragma once

#include <MeshCore.h>
#include <Arduino.h>
#include <helpers/NRF52Board.h>
#if defined(EBYTE_E22_900M33S)
#include <helpers/INA3221Battery.h>
#endif

#define  PIN_VBAT_READ 17
#define  ADC_MULTIPLIER   (1.815f) // dependent on voltage divider resistors. TODO: more accurate battery tracking

class PromicroBoard : public NRF52BoardDCDC {
protected:
  uint8_t btn_prev_state;
  float adc_mult = ADC_MULTIPLIER;

public:
  PromicroBoard() : NRF52Board("ProMicro_OTA") {}
  void begin();

  #define BATTERY_SAMPLES 8

  uint16_t getBattMilliVolts() override {
#if defined(EBYTE_E22_900M33S)
    // Same physical channel, address and validity limit as the E22 guard.
    // The onboard ADC is not wired to the cell in the boosted-rail build.
#ifdef TELEM_INA3221_ADDRESS
    constexpr uint8_t address = TELEM_INA3221_ADDRESS;
#else
    constexpr uint8_t address = 0x42; // existing telemetry/guard default
#endif
    static_assert(address >= 0x40 && address <= 0x43,
                  "Invalid INA3221 battery address");
    uint16_t mv = 0;
    // Numeric board API: zero denotes an unavailable reading here. Never
    // report the disconnected CPU ADC or the guard's 65535 error sentinel.
    return ina3221_battery::read(address, 2, mv) && mv <= 4500 ? mv : 0;
#else
    analogReadResolution(12);

    uint32_t raw = 0;
    for (int i = 0; i < BATTERY_SAMPLES; i++) {
      raw += analogRead(PIN_VBAT_READ);
    }
    raw = raw / BATTERY_SAMPLES;
    return (adc_mult * raw);
#endif
  }

  bool setAdcMultiplier(float multiplier) override {
    if (multiplier == 0.0f) {
      adc_mult = ADC_MULTIPLIER;}
    else {
      adc_mult = multiplier;
    }
    return true;
  }
  float getAdcMultiplier() const override {
    if (adc_mult == 0.0f) {
      return ADC_MULTIPLIER;
    } else {
      return adc_mult;
    }
  }

  const char* getManufacturerName() const override {
#ifdef EBYTE_E22_900M33S
    return "ProMicro E22S33";
#else
    return "ProMicro DIY";
#endif
  }

  int buttonStateChanged() {
    #ifdef BUTTON_PIN
      uint8_t v = digitalRead(BUTTON_PIN);
      if (v != btn_prev_state) {
        btn_prev_state = v;
        return (v == LOW) ? 1 : -1;
      }
    #endif
      return 0;
  }
};
