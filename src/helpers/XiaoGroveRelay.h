#pragma once

#if defined(SEEED_XIAO_S3) && defined(XIAO_S3_GROVE_RELAY)
#include <Arduino.h>
#include <stdio.h>
#include <string.h>

// Grove Relay SIG on expansion-board A0/D0. Active HIGH; no input feedback.
namespace xiao_grove_relay {
inline void set(bool on) {
  digitalWrite(D0, on ? HIGH : LOW);
  pinMode(D0, OUTPUT);
}
inline void begin() { set(false); }
inline bool isOn() { return digitalRead(D0) == HIGH; }

// Repeater commands are volatile, matching the existing repeater relay API.
// The sensor uses ThresholdStore for its enable flag and saved output state.
inline bool handleCommand(const char* command, char* reply, size_t size) {
  if (!strcmp(command, "relay on") || !strcmp(command, "relay off")) {
    const bool on = !strcmp(command, "relay on");
    set(on);
    snprintf(reply, size, "OK relay=%s", on ? "on" : "off");
  } else if (!strcmp(command, "relay status")) {
    snprintf(reply, size, "relay=%s", isOn() ? "on" : "off");
  } else if (!strcmp(command, "relay diag")) {
    snprintf(reply, size, "relay=%s pin=D0 gpio=%d active=high",
             isOn() ? "on" : "off", (int)D0);
  } else if (!strcmp(command, "get io")) {
    snprintf(reply, size, "relay=%d input=NA", isOn() ? 1 : 0);
  } else if (!strcmp(command, "relay") || !strncmp(command, "relay ", 6)) {
    snprintf(reply, size, "ERR relay on/off/status/diag");
  } else {
    return false;
  }
  return true;
}
} // namespace xiao_grove_relay
#endif
