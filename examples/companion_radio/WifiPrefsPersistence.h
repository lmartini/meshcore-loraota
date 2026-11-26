#pragma once
#include <string.h>

namespace wifi_prefs {
// Compare only fields controlled by the local name/Wi-Fi CLI. Never print secrets.
template <typename Prefs>
bool matches(const Prefs& saved, const Prefs& current) {
  return strcmp(saved.node_name, current.node_name) == 0
#ifdef ENABLE_WIFI_INTERFACE
         && strcmp(saved.wifi_ssid, current.wifi_ssid) == 0 &&
         strcmp(saved.wifi_pwd, current.wifi_pwd) == 0 &&
         saved.wifi_enabled == current.wifi_enabled
#endif
#ifdef MESHCORE_DUAL_TRANSPORT
         && saved.connection_mode == current.connection_mode
#endif
         ;
}

template <typename Store, typename Prefs>
bool saveVerified(Store& store, Prefs& prefs) {
  if (!store.savePrefs(prefs)) return false;
  auto file = store.openRead("/prefs.json");
  if (!file) return false;
  Prefs saved;
  const bool parsed = saved.loadSerial(file);
  file.close();
  return parsed && matches(saved, prefs);
}
} // namespace wifi_prefs
