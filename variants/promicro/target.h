#pragma once

#define RADIOLIB_STATIC_ONLY 1
#include <RadioLib.h>
#include <helpers/radiolib/RadioLibWrappers.h>
#include <PromicroBoard.h>
#include <helpers/radiolib/CustomSX1262Wrapper.h>
#ifdef EBYTE_E22_900M33S
  #include "E22M33SRadio.h"
  // These are Arduino indices, NOT raw nRF52840 port numbers.
  static_assert(SX126X_RXEN == 2, "M33S RXEN must use P0.17 / Arduino 2");
  static_assert(SX126X_TXEN == -1, "M33S TXEN is wired to radio DIO2");
  static_assert(SX126X_DIO2_AS_RF_SWITCH, "M33S requires DIO2 RF switching");
  static_assert(SX126X_DIO3_TCXO_VOLTAGE == 1.8f, "M33S TCXO requires 1.8 V");
  static_assert(P_LORA_NSS == 13 && P_LORA_DIO_1 == 11 && P_LORA_RESET == 10 &&
                P_LORA_BUSY == 16 && P_LORA_MISO == 15 && P_LORA_SCLK == 12 &&
                P_LORA_MOSI == 14, "M33S wiring requires the standard ProMicro map");
  static_assert(PIN_BOARD_SDA == 8 && PIN_BOARD_SCL == 7,
                "Sensor bus must use P1.04 SDA / P0.11 SCL");
  static_assert(LORA_TX_POWER >= E22M33SRadio::kMinChipPowerDbm &&
                LORA_TX_POWER <= E22M33SRadio::kMaxChipPowerDbm,
                "M33S startup chip drive must be between -9 and +8 dBm");
#endif
#include <helpers/AutoDiscoverRTCClock.h>
#ifdef DISPLAY_CLASS
  #include <helpers/ui/SSD1306Display.h>
  #include <helpers/ui/MomentaryButton.h>
  #include <UITask.h>
#endif

#include <helpers/sensors/EnvironmentSensorManager.h>

extern PromicroBoard board;
extern WRAPPER_CLASS radio_driver;
extern AutoDiscoverRTCClock rtc_clock;
extern EnvironmentSensorManager sensors;

#ifdef DISPLAY_CLASS
  extern DISPLAY_CLASS display;
  extern MomentaryButton user_btn;
  extern UITask ui_task;
#endif

bool radio_init();
mesh::LocalIdentity radio_new_identity();

