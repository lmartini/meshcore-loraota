#ifdef MESHCORE_DUAL_TRANSPORT
#include "ConnectionMode.h"
#include "MyMesh.h"
#include "lora_ota/App.h"

extern MyMesh the_mesh;
namespace connection_mode {
static Mode running = BLE;
static bool reboot_pending = false;
static uint32_t requested_at = 0;
void begin(const NodePrefs& prefs) {
  running = effective(prefs.connection_mode, prefs.wifi_enabled, prefs.getWifiSSID());
}
bool isWifi() { return running == WIFI; }
bool pending() { return reboot_pending; }
bool command(const char* text, char* reply, size_t capacity) {
  NodePrefs* prefs = the_mesh.getNodePrefs();
  if (!strcmp(text, "get connection")) {
    snprintf(reply, capacity, "active=%s saved=%s reboot=%s", isWifi() ? "wifi" : "ble",
             prefs->connection_mode == WIFI ? "wifi" : "ble", pending() ? "pending" : "no");
    return true;
  }
  if (strncmp(text, "set connection ", 15)) return false;
  const char* value = text + 15;
  if (strcmp(value, "ble") && strcmp(value, "wifi")) {
    snprintf(reply, capacity, "Use set connection ble|wifi");
    return true;
  }
  if (companion_ota::active() || companion_ota::transitioning() || pending()) {
    snprintf(reply, capacity, "Busy: return to companion or wait for restart");
    return true;
  }
  const Mode next = !strcmp(value, "wifi") ? WIFI : BLE;
  if (next == WIFI && !prefs->getWifiSSID()[0]) {
    snprintf(reply, capacity, "Set wifi.ssid and wifi.pwd before selecting wifi");
    return true;
  }
  const uint8_t old_mode = prefs->connection_mode, old_enabled = prefs->wifi_enabled;
  prefs->connection_mode = next;
  if (next == WIFI) prefs->wifi_enabled = 1;
  if (!the_mesh.savePrefsVerified()) {
    prefs->connection_mode = old_mode;
    prefs->wifi_enabled = old_enabled;
    snprintf(reply, capacity, "Error: settings not saved/verified; no restart");
    return true;
  }
  // Restart even when reselecting the current mode: credentials or PIN may
  // have changed since boot and must be applied by the same command.
  requested_at = millis();
  reboot_pending = true;
  snprintf(reply, capacity, "Saved %s mode; restarting", value);
  return true;
}
void loop() {
  // Leave time for the CLI reply/display and do not reboot with BOOT held low.
  if (pending() && uint32_t(millis() - requested_at) >= 1500 &&
      digitalRead(0) != LOW && digitalRead(21) != LOW &&
      !companion_ota::active() && !companion_ota::transitioning()) {
    board.reboot();
  }
}
}
#endif
