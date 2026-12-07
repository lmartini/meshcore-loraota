#pragma once

#include <helpers/radiolib/CustomSX1262.h>

// E22-900M33S has an external PA. These values are SX1262 chip-drive dBm,
// NOT the amplified module output. Never use the bare-SX1262 22 dBm setting.
class E22M33SRadio : public CustomSX1262 {
public:
  static constexpr int8_t kMinChipPowerDbm = -9;
  // Ebyte specifies a 9 dBm ceiling; use the reference design's 8 dBm cap.
  static constexpr int8_t kMaxChipPowerDbm = 8;

  // Must remain implicit: target.cpp uses RADIO_CLASS radio = new Module(...).
  E22M33SRadio(Module* mod) : CustomSX1262(mod) {}

  static constexpr int8_t clampChipPower(int8_t power) {
    return power < kMinChipPowerDbm ? kMinChipPowerDbm :
           power > kMaxChipPowerDbm ? kMaxChipPowerDbm : power;
  }

  int16_t setOutputPower(int8_t power) override {
    // Covers begin(), restored preferences and runtime calls via PhysicalLayer.
    // Use RadioLib 7.8.1's conventional PA settings, not its optional optimized
    // bare-chip PA table. Preserve the checked command value for commissioning.
    return SX1262::setOutputPower(clampChipPower(power), false);
  }

  int16_t checkOutputPower(int8_t power, int8_t* clipped) override {
    const int8_t safePower = clampChipPower(power);
    if (clipped != nullptr) {
      *clipped = safePower;
    }
    // Also reject out-of-range calls to SX1262's non-virtual two-argument API.
    return power == safePower ? RADIOLIB_ERR_NONE : RADIOLIB_ERR_INVALID_OUTPUT_POWER;
  }
};
