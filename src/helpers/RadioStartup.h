#pragma once

#include <Arduino.h>
#include <target.h>
#include <type_traits>

#if defined(RAK_4631) || defined(RAK_3401) || defined(GAT562_30S_MESH_KIT)
#define MESHCORE_SWITCHED_RADIO_STARTUP
extern RADIO_CLASS radio;
#endif

#if defined(ESP32)
#include <esp_sleep.h>
#endif

// Used only by repeater and sensor setup, before display/sensor/mesh startup.
namespace radio_startup {
static constexpr uint16_t MIN_BATTERY_MV = 3300;
static constexpr uint32_t RETRY_MS = 30UL * 60UL * 1000UL;

#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
// Keep the OTA watchdog alive during the bounded USB wait, before board init.
inline void debugFeedInternalWatchdog() {
  if (NRF_WDT->RUNSTATUS) {
    for (unsigned i = 0; i < 8; ++i) {
      if (NRF_WDT->RREN & (1UL << i)) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
    }
  }
}

inline void debugTrace(const char* message) {
  if (Serial) {
    Serial.println(message);
    delay(20);
  }
}
#endif

inline void beginBoard() {
#if defined(MESHCORE_SWITCHED_RADIO_STARTUP) || defined(XIAO_NRF52)
  // Bypass the old 3.3 V SYSTEMOFF boot lock for these two server roles.
  // Their timer-based retry owns startup power management instead.
  board.beginForRadioStartup();
#else
  board.begin();
#endif
}

inline void feedStartupWatchdogs() {
#if defined(NRF52_PLATFORM)
  // LoRa OTA can hand us a running watchdog. Do not confirm a trial image
  // before setup succeeds, but keep this intentional wait from resetting it.
  if (NRF_WDT->RUNSTATUS) {
    for (unsigned i = 0; i < 8; ++i) {
      if (NRF_WDT->RREN & (1UL << i)) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
    }
  }
#endif
#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.loop();
#endif
}

inline void waitForRetry() {
#if defined(NRF52_PLATFORM)
  // Use the RTOS tick counter directly: this core's millis() converts ticks
  // to ms and resets early when the underlying 1024 Hz counter wraps.
  const TickType_t started = xTaskGetTickCount();
  const TickType_t duration = pdMS_TO_TICKS(RETRY_MS);
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  TickType_t last_debug = started;
  bool debug_reported = false;
#endif
  for (;;) {
    const TickType_t elapsed = (TickType_t)(xTaskGetTickCount() - started);
    if (elapsed >= duration) break;
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
    if (Serial && (!debug_reported || (TickType_t)(xTaskGetTickCount() - last_debug) >= pdMS_TO_TICKS(5000))) {
      last_debug = xTaskGetTickCount();
      debug_reported = true;
      Serial.printf("BOOT: radio retry pending, %lu seconds remaining; CLI not running\n",
                    (unsigned long)((duration - elapsed) / configTICK_RATE_HZ));
    }
#endif
    feedStartupWatchdogs();
    const TickType_t remaining = duration - elapsed;
    const TickType_t slice = pdMS_TO_TICKS(1000);
    // Blocking the task allows the core's tickless idle to enter SYSTEMON
    // sleep. One-second slices service the watchdog, not the radio.
    vTaskDelay(remaining < slice ? remaining : slice);
  }
#else
  const uint32_t started = millis();
  for (;;) {
    const uint32_t elapsed = (uint32_t)(millis() - started);
    if (elapsed >= RETRY_MS) break;
    feedStartupWatchdogs();
    const uint32_t remaining = RETRY_MS - elapsed;
    const uint32_t slice = remaining < 1000 ? remaining : 1000;
#if defined(ESP32)
    // A failed radio may leave DIO1 high. Do not use the normal radio-IRQ
    // wake source, which could prevent the CPU from sleeping at all.
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_timer_wakeup((uint64_t)slice * 1000ULL);
    esp_light_sleep_start();
    delay(1);  // yield to the framework/task watchdog
#else
    (void)slice;
    board.sleep(1);
    delay(1);
#endif
  }
#endif
  feedStartupWatchdogs();
}

inline void beginRadio(void (*batteryGate)() = nullptr, bool externalBattery = false) {
#if defined(EBYTE_E22_900M33S)
  unsigned quickRetries = 2;
#endif
  for (;;) {
    feedStartupWatchdogs();
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: external battery gate starting");
#endif
    if (batteryGate) batteryGate();
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: external battery gate returned");
#endif
#if defined(RADIO_CLASS)
  #if defined(MESHCORE_ESP32_LORA_OTA) && defined(SEEED_XIAO_S3) && !defined(PIN_VBAT_READ)
    const bool needs_battery_gate = false; // this variant has no battery ADC
  #else
    const bool needs_battery_gate = std::is_base_of<SX1262, RADIO_CLASS>::value;
  #endif
#else
    const bool needs_battery_gate = false;
#endif
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
    if (externalBattery) {
      radio_startup::debugTrace("BOOT: board battery gate bypassed (external guard or explicit override)");
    } else {
      radio_startup::debugTrace("BOOT: board battery voltage reading starting");
    }
#endif
    const uint16_t battery_mv = externalBattery ? 0 : board.getBattMilliVolts();
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
    if (!externalBattery && Serial) {
      Serial.printf("BOOT: board battery=%u mV needsGate=%u\n",
                    (unsigned)battery_mv, (unsigned)needs_battery_gate);
      delay(20);
    }
#endif
#if defined(XIAO_S3_EXPANSION_OLED) && defined(SEEED_XIAO_S3) && !defined(PIN_VBAT_READ)
    // This XIAO has no battery ADC: its zero return means unavailable.
    // Keep the existing low-voltage gate on boards with battery sensing.
    const bool have_battery_adc = false;
#else
    const bool have_battery_adc = true;
#endif
    if (!externalBattery && needs_battery_gate && have_battery_adc && battery_mv <= MIN_BATTERY_MV) {
      // Zero/invalid-low readings also fail closed. No external-power bypass.
      Serial.printf("Radio startup: battery %u mV <= 3300 mV; retry in 30 min\n",
                    (unsigned)battery_mv);
    } else {
#if defined(MESHCORE_SWITCHED_RADIO_STARTUP)
      board.setRadioStartupPower(true);
#endif
#if defined(XIAO_NRF52) || defined(EBYTE_E22_900M33S)
      digitalWrite(P_LORA_RESET, HIGH);
      delay(10);
#endif
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: radio_init starting");
#endif
      if (radio_init()) return;
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: radio_init failed");
#endif
#if defined(EBYTE_E22_900M33S)
      board.holdRadioReset();
      SPI.end();
      if (quickRetries) {
        --quickRetries;
        Serial.println("Radio startup: E22 init failed; hardware reset and retry in 1 s");
        feedStartupWatchdogs();
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue; // recheck the INA gate before releasing reset
      }
#endif
      Serial.println("Radio startup: initialization failed; retry in 30 min");
#if defined(MESHCORE_SWITCHED_RADIO_STARTUP)
      // RadioLib's Module has now been initialized, even if begin() failed.
      // Best-effort cold sleep; on an unresponsive chip hold hardware reset.
      if (::radio.sleep(false) != RADIOLIB_ERR_NONE) {
        digitalWrite(P_LORA_RESET, LOW);
      }
      SPI.end();
#elif !defined(EBYTE_E22_900M33S)
      radio_driver.powerOff();
#endif
    }
#if defined(MESHCORE_SWITCHED_RADIO_STARTUP)
    board.setRadioStartupPower(false);
#endif
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: entering 30 minute retry; CLI not running");
#endif
    waitForRetry();
  }
}
}  // namespace radio_startup

#undef MESHCORE_SWITCHED_RADIO_STARTUP
