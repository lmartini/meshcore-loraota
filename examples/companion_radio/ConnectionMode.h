#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef MESHCORE_DUAL_TRANSPORT
#if !defined(BLE_PIN_CODE) || !defined(ENABLE_WIFI_INTERFACE) || !defined(MESHCORE_LORA_OTA_COMPANION)
#error "Dual transport requires BLE, Wi-Fi and the OTA companion CLI"
#endif
class NodePrefs;
namespace connection_mode {
enum Mode : uint8_t { BLE = 0, WIFI = 1 };
// Invalid or incomplete Wi-Fi settings must leave a usable BLE companion.
inline Mode effective(uint8_t saved, bool wifi_enabled, const char* ssid) {
  return saved == WIFI && wifi_enabled && ssid && ssid[0] ? WIFI : BLE;
}
void begin(const NodePrefs& prefs);
bool isWifi();
bool pending();
bool command(const char* text, char* reply, size_t capacity);
void loop();
}
#endif
