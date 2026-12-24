#include <Arduino.h>
#include <Wire.h>

#include "PromicroBoard.h"

#if defined(EBYTE_E22_900M33S)
// The boost rail remains powered across NVIC_SystemReset. Do not depend
// on SPI, BUSY, or a successful radio sleep command to finish a reboot.
void PromicroBoard::holdRadioReset() {
    digitalWrite(P_LORA_NSS, HIGH);
    pinMode(P_LORA_NSS, OUTPUT);
    digitalWrite(SX126X_RXEN, LOW);
    pinMode(SX126X_RXEN, OUTPUT);
    digitalWrite(P_LORA_RESET, LOW);
    pinMode(P_LORA_RESET, OUTPUT);
}

void PromicroBoard::reboot() {
    holdRadioReset();
    NRF52Board::reboot();
}
#endif

void PromicroBoard::begin() {    
    NRF52Board::begin();
#if defined(EBYTE_E22_900M33S)
    holdRadioReset();
#ifdef NRF52_POWER_MANAGEMENT
    // Capture and clear sticky reset flags without enabling the ADC gate.
    pwrmgtInit();
#endif
#endif
  
    pinMode(PIN_VBAT_READ, INPUT);

    #ifdef BUTTON_PIN
      pinMode(BUTTON_PIN, INPUT_PULLUP);
    #endif

    #if defined(PIN_BOARD_SDA) && defined(PIN_BOARD_SCL)
      Wire.setPins(PIN_BOARD_SDA, PIN_BOARD_SCL);
    #endif
    
    Wire.begin();

    pinMode(SX126X_POWER_EN, OUTPUT);
    digitalWrite(SX126X_POWER_EN, HIGH);
    delay(10);   // give sx1262 some time to power up
}
