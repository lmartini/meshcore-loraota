#if defined(ESP32) && defined(Vision_Master_E290)
#include "E290BatteryProtection.h"
#include "e290_battery/Guard.h"
#include "e290_battery/Recovery.h"
#include <target.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
#ifdef ENABLE_WIFI_INTERFACE
#include <esp_wifi.h>
#endif
#ifdef BLE_PIN_CODE
#include <esp_bt.h>
#include <esp_bt_main.h>
#endif
#ifdef MESHCORE_LORA_OTA_COMPANION
#include "lora_ota/App.h"
#endif

extern RADIO_CLASS radio;
namespace e290_battery {
static E290BatteryGuard guard(board);
static RTC_NOINIT_ATTR Recovery recovery;
static RTC_NOINIT_ATTR uint32_t radio_sleep_cookie;
static constexpr uint32_t RADIO_ASLEEP = 0xE290510FUL;

static void drive(int pin, int level, bool hold) {
  // Set the next output state before releasing a retained pad hold.
  digitalWrite(pin, level);
  pinMode(pin, OUTPUT);
  gpio_hold_dis((gpio_num_t)pin);
  digitalWrite(pin, level);
  if (hold) gpio_hold_en((gpio_num_t)pin);
}

static void quietPins(bool hold) {
  // Do not reset a successfully sleeping SX1262: that would lose its sleep
  // state. Before initialization (or after an error), keep it in reset.
  drive(P_LORA_RESET, radio_sleep_cookie == RADIO_ASLEEP ? HIGH : LOW, hold);
  drive(P_LORA_NSS, HIGH, hold);
#ifdef SX126X_RXEN
  drive(SX126X_RXEN, LOW, hold);
#endif
  drive(PIN_VEXT_EN, !PIN_VEXT_EN_ACTIVE, hold);
  drive(PIN_ADC_CTRL, LOW, hold);
#ifdef P_LORA_TX_LED
  drive(P_LORA_TX_LED, LOW, hold);
#endif
}

[[noreturn]] static void sleepFor(uint32_t seconds, bool running) {
  if (running) {
#ifdef MESHCORE_LORA_OTA_COMPANION
    companion_ota::prepareBatterySleep();
#endif
#ifdef ENABLE_WIFI_INTERFACE
    esp_wifi_stop();
#endif
#ifdef BLE_PIN_CODE
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_ENABLED) esp_bluedroid_disable();
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED) esp_bt_controller_disable();
#endif
    radio.clearDio1Action();
    radio_sleep_cookie = radio.sleep(false) == 0 ? RADIO_ASLEEP : 0;
#ifdef DISPLAY_CLASS
    // Never wait for the panel at cutoff. quietPins cuts VEXT directly.
#ifdef MESHCORE_LORA_OTA_COMPANION
    if (!companion_ota::displayPending())
#endif
      display.turnOff();
#endif
    if (sensors.getLocationProvider()) sensors.getLocationProvider()->stop();
    Wire.end();
  }
  quietPins(true);
  gpio_deep_sleep_hold_en();
  // Radio IRQs/buttons must not cause repeated immediate boots at low voltage.
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_enable_timer_wakeup(uint64_t(seconds) * 1000000ULL);
  // No Serial.flush(), preference writes or display update at the cutoff.
  esp_deep_sleep_start();
  for (;;) {} // esp_deep_sleep_start never returns
}

void beforeBoardBegin() {
  if (esp_reset_reason() != ESP_RST_DEEPSLEEP) radio_sleep_cookie = 0;
  quietPins(false);
  gpio_deep_sleep_hold_dis();
  pinMode(PIN_VBAT_READ, INPUT);
  adcAttachPin(PIN_VBAT_READ);
  guard.begin(); // reads only; missing/corrupt records use the RAK defaults
  const bool timer_wake = esp_reset_reason() == ESP_RST_DEEPSLEEP &&
                         esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
  if (esp_reset_reason() == ESP_RST_POWERON || !recovery.active()) recovery.clear();
#ifdef E290_REPEATER
  // On deep sleep wake neither Wire nor the switched rail is initialized.
  if (guard.externalSource()) {
    drive(PIN_VEXT_EN, PIN_VEXT_EN_ACTIVE, false);
    delay(50);
    Wire.begin(PIN_BOARD_SDA, PIN_BOARD_SCL);
  }
  const auto reading = guard.sample();
  if (guard.externalSource()) Wire.end(); // normal board.begin() owns Wire
  const uint16_t mv = reading.mv;
  const auto& limits = reading.limits;
  const uint16_t max_mv = reading.external ? 26000 : 5000;
  const bool blocked = reading.external ? (guard.settings().enabled && mv < limits.shutdown_mv)
                                        : (mv <= 3300 || mv > max_mv);
#else
  const uint16_t mv = board.getBattMilliVolts();
  const auto& limits = guard.settings();
  const uint16_t max_mv = 5000;
  // Match the uploaded tree's >3300 mV boot gate, even with runtime protection off.
  const bool blocked = mv <= 3300 || mv > max_mv;
#endif
  if (blocked) {
    recovery.start();
    Serial.printf("Battery: boot blocked at %u mV; retry in 30s\n", mv);
    sleepFor(30, false);
  }
  if (recovery.active() && guard.settings().enabled) {
    if (!recovery.sample(mv, limits.recovery_mv, limits.delay_seconds, timer_wake, max_mv)) {
      Serial.printf("Battery: recovering %u mV, held %lus/%lus; retry in 30s\n", mv,
        (unsigned long)recovery.held_seconds, (unsigned long)limits.delay_seconds);
      sleepFor(30, false);
    }
  }
  recovery.clear();
  radio_sleep_cookie = 0; // subsequent radio_init() owns/reset the radio
  // board.begin() and radio_init() may now configure the previously quiet pins.
}

#ifdef E290_REPEATER
bool confirming() { return guard.confirming(); }
#ifdef HSM_REPEATER
bool hsmHealthy() {
  static uint32_t last=0;
  static bool ok=false;
  if (!last || millis()-last>=5000) {
    const auto r=guard.sample();
    ok=r.mv>=r.limits.warning_mv && r.mv<=(r.external ? 26000 : 5000);
    last=millis();
  }
  return ok && !guard.confirming();
}
#endif
#endif
void poll() {
  if (!guard.poll()) return;
  recovery.start();
  Serial.println("Battery: confirmed low voltage; entering deep sleep");
  sleepFor(30, true);
}
void radioFailed() {
  radio_sleep_cookie = 0;
  // No high-current endless halt if the radio is absent or initialization fails.
  Serial.println("Radio startup failed; sleeping for 30 minutes");
  sleepFor(1800, false);
}
bool command(const char* text, char* reply, size_t capacity) {
  return guard.handleCommand(text, reply, capacity);
}
}
#endif
