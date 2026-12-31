#pragma once

// RAK13001 and optional XIAO S3 Grove Relay GPIO/remote CLI commands.
// Include after SensorMesh.h and ThresholdStore.h in simple_sensor/main.cpp.
// Uses the exact same persisted ThresholdStore settings as voltage alarms.

#include <Arduino.h>
#include <helpers/XiaoGroveRelay.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The RAK3401 with RAK13302 uses WB_IO4 for SX1262 reset and has no WB_SW1.
// Never drive that pin as a relay, even if saved settings enable the module.
#if defined(RAK_BOARD) && !defined(RAK_3401)
#define MESHCORE_SENSOR_RAK13001 1
#endif

// No identification chip exists on the GPIO-only RAK13001: opt-in is required.
// GPIO4 may also be probed by GPS code, so call this AFTER sensors.begin().
inline void sensorIOApply(const ThresholdStore& cfg) {
#if defined(MESHCORE_SENSOR_RAK13001)
  if (!cfg.relayEnabled()) return;   // don't claim WB_IO4 without the module

  // Set the desired output latch before enabling the relay GPIO and supply.
  // This avoids a software-generated OFF pulse when restoring saved ON.
  digitalWrite(WB_IO4, cfg.relayOn() ? HIGH : LOW);
  pinMode(WB_IO4, OUTPUT);

  // Keep the switched peripheral supply enabled (may also power INA3221).
  digitalWrite(WB_IO2, HIGH);
  pinMode(WB_IO2, OUTPUT);

  pinMode(WB_SW1, INPUT_PULLUP);
#elif defined(SEEED_XIAO_S3) && defined(XIAO_S3_GROVE_RELAY)
  xiao_grove_relay::set(cfg.relayEnabled() && cfg.relayOn());
#else
  (void)cfg;
#endif
}

#if defined(MESHCORE_SENSOR_RAK13001)
inline bool sensorIORelayEnergized() {
  // Read the output latch: the nRF52 input buffer can be disconnected in OUTPUT mode.
  return (NRF_P0->OUT & (1UL << 4)) != 0;  // WB_IO4 is P0.04 on RAK4631
}

inline bool sensorIOInputActive() {
  return digitalRead(WB_SW1) == LOW;
}
#endif

inline void sensorIODisablePins() {
#if defined(MESHCORE_SENSOR_RAK13001)
  digitalWrite(WB_IO4, LOW);   // drop relay first
  pinMode(WB_IO4, INPUT);      // release relay pin for other peripherals
  // Do NOT disable WB_IO2; it may supply other WisBlock modules.
#elif defined(SEEED_XIAO_S3) && defined(XIAO_S3_GROVE_RELAY)
  xiao_grove_relay::set(false); // keep dedicated relay output driven OFF
#endif
}

inline bool sensorIOChannel(const char* s, int& index) {
  if (s && s[0] >= '2' && s[0] <= '4' && s[1] == '\0') {
    index = s[0] - '2';
    return true;
  }
  return false;
}
inline bool sensorIOKind(const char* s, ThresholdStore::Kind& kind) {
  if (s && strcmp(s, "low") == 0) { kind = ThresholdStore::ALARM_LOW; return true; }
  if (s && strcmp(s, "high") == 0) { kind = ThresholdStore::ALARM_HIGH; return true; }
  return false;
}
inline bool sensorIOMillivolts(const char* s, uint16_t& result) {
  if (!s || !*s || *s == '-' || *s == '+') return false;
  char* end = nullptr;
  float f = strtof(s, &end);
  if (end == s || *end != '\0' || !(f >= 0.0f && f <= 26.0f)) return false;
  result = static_cast<uint16_t>(f * 1000.0f + 0.5f);
  return true;
}

// reply points to MeshCore's 160-byte response buffer. Return true if handled.
inline bool sensorIOHandle(ThresholdStore& cfg, const char* command,
                           char* reply, size_t reply_size) {
  if (!command || !reply || reply_size < 32) return false;
  if (strncmp(command, "threshold", 9) != 0 &&
      strncmp(command, "relay", 5) != 0 &&
      strncmp(command, "get io", 6) != 0) return false;

  char work[160];
  if (strlen(command) >= sizeof(work)) {
    snprintf(reply, reply_size, "ERR command too long");
    return true;
  }
  strcpy(work, command);
  char* argv[8] = {};
  int argc = 0;
  char* saved = nullptr;
  for (char* t = strtok_r(work, " \t", &saved);
       t && argc < 8; t = strtok_r(nullptr, " \t", &saved)) argv[argc++] = t;
  if (!argc) return false;

#if !defined(MESHCORE_SENSOR_RAK13001) && !(defined(SEEED_XIAO_S3) && defined(XIAO_S3_GROVE_RELAY))
  if (strcmp(argv[0], "relay") == 0 || strcmp(argv[0], "get") == 0) {
#if defined(RAK_3401)
    snprintf(reply, reply_size, "ERR RAK3401 uses relay pin for radio reset");
#else
    snprintf(reply, reply_size, "ERR relay requires WisBlock RAK13001 hardware");
#endif
    return true;
  }
#endif
#if defined(MESHCORE_SENSOR_RAK13001) || (defined(SEEED_XIAO_S3) && defined(XIAO_S3_GROVE_RELAY))
  if (strcmp(argv[0], "relay") == 0) {
    if (argc == 2 && strcmp(argv[1], "status") == 0) {
#if defined(MESHCORE_SENSOR_RAK13001)
      snprintf(reply, reply_size, "relay enabled=%d stored=%s pin_dir=%lu pin_out=%lu",
        cfg.relayEnabled() ? 1 : 0, cfg.relayOn() ? "on" : "off",
        (unsigned long)((NRF_P0->DIR >> 4) & 1UL),
        (unsigned long)((NRF_P0->OUT >> 4) & 1UL));
#else
      snprintf(reply, reply_size, "relay enabled=%d stored=%s output=%s pin=D0",
        cfg.relayEnabled() ? 1 : 0, cfg.relayOn() ? "on" : "off",
        xiao_grove_relay::isOn() ? "on" : "off");
#endif
      return true;
    }
    if (argc == 2 && strcmp(argv[1], "diag") == 0) {
#if defined(MESHCORE_SENSOR_RAK13001)
      snprintf(reply, reply_size,
        "enabled=%d stored=%d pwrdir=%lu pwrout=%lu dir=%lu out=%lu",
        cfg.relayEnabled() ? 1 : 0, cfg.relayOn() ? 1 : 0,
        (unsigned long)((NRF_P1->DIR >> 2) & 1UL),
        (unsigned long)((NRF_P1->OUT >> 2) & 1UL),
        (unsigned long)((NRF_P0->DIR >> 4) & 1UL),
        (unsigned long)((NRF_P0->OUT >> 4) & 1UL));
#else
      snprintf(reply, reply_size, "enabled=%d stored=%d output=%d pin=D0 gpio=%d active=high",
        cfg.relayEnabled() ? 1 : 0, cfg.relayOn() ? 1 : 0,
        xiao_grove_relay::isOn() ? 1 : 0, (int)D0);
#endif
      return true;
    }
    if (argc == 2 && strcmp(argv[1], "enable") == 0) {
      if (!cfg.setRelayEnabled(true)) snprintf(reply, reply_size, "ERR flash save");
      else {
        sensorIOApply(cfg);
        snprintf(reply, reply_size, "OK relay enabled state=%s saved",
                 cfg.relayOn() ? "on" : "off");
      }
      return true;
    }
    if (argc == 2 && strcmp(argv[1], "disable") == 0) {
      bool was_enabled = cfg.relayEnabled();
      if (!cfg.setRelayEnabled(false)) snprintf(reply, reply_size, "ERR flash save");
      else {
        if (was_enabled) sensorIODisablePins();
        snprintf(reply, reply_size, "OK relay disabled (off) saved");
      }
      return true;
    }
    if (argc == 2 && (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0)) {
      if (!cfg.relayEnabled()) {
        snprintf(reply, reply_size, "ERR relay disabled; use relay enable");
      } else {
        bool on = strcmp(argv[1], "on") == 0;
        if (!cfg.setRelayOn(on)) snprintf(reply, reply_size, "ERR flash save");
        else {
          sensorIOApply(cfg);
          snprintf(reply, reply_size, "OK relay=%s saved", on ? "on" : "off");
        }
      }
      return true;
    }
    snprintf(reply, reply_size, "ERR relay enable/disable/on/off/status/diag");
    return true;
  }

  if (strcmp(argv[0], "get") == 0 && argc == 2 &&
      strcmp(argv[1], "io") == 0) {
    if (!cfg.relayEnabled()) snprintf(reply, reply_size, "relay=disabled input=NA");
#if defined(MESHCORE_SENSOR_RAK13001)
    else snprintf(reply, reply_size, "relay=%d input=%d",
      (int)sensorIORelayEnergized(), (int)sensorIOInputActive());
#else
    else snprintf(reply, reply_size, "relay=%d input=NA", xiao_grove_relay::isOn() ? 1 : 0);
#endif
    return true;
  }

#endif
  if (strcmp(argv[0], "threshold") != 0) return false;
  if (argc == 2 && strcmp(argv[1], "list") == 0) {
    // Compact mV output fits the 160-byte MeshCore reply buffer.
    snprintf(reply, reply_size,
      "2:L%d %u/%u H%d %u/%u;3:L%d %u/%u H%d %u/%u;4:L%d %u/%u H%d %u/%u mV",
      cfg.enabled(0,ThresholdStore::ALARM_LOW),
      cfg.tripMilliVolts(0,ThresholdStore::ALARM_LOW),cfg.clearMilliVolts(0,ThresholdStore::ALARM_LOW),
      cfg.enabled(0,ThresholdStore::ALARM_HIGH),
      cfg.tripMilliVolts(0,ThresholdStore::ALARM_HIGH),cfg.clearMilliVolts(0,ThresholdStore::ALARM_HIGH),
      cfg.enabled(1,ThresholdStore::ALARM_LOW),
      cfg.tripMilliVolts(1,ThresholdStore::ALARM_LOW),cfg.clearMilliVolts(1,ThresholdStore::ALARM_LOW),
      cfg.enabled(1,ThresholdStore::ALARM_HIGH),
      cfg.tripMilliVolts(1,ThresholdStore::ALARM_HIGH),cfg.clearMilliVolts(1,ThresholdStore::ALARM_HIGH),
      cfg.enabled(2,ThresholdStore::ALARM_LOW),
      cfg.tripMilliVolts(2,ThresholdStore::ALARM_LOW),cfg.clearMilliVolts(2,ThresholdStore::ALARM_LOW),
      cfg.enabled(2,ThresholdStore::ALARM_HIGH),
      cfg.tripMilliVolts(2,ThresholdStore::ALARM_HIGH),cfg.clearMilliVolts(2,ThresholdStore::ALARM_HIGH));
    return true;
  }
  if (argc == 2 && strcmp(argv[1], "reset") == 0) {
    snprintf(reply, reply_size, cfg.reset() ?
      "OK threshold defaults saved (relay unchanged)" : "ERR flash save");
    return true;
  }

  int i = -1;
  if (argc >= 3 && !sensorIOChannel(argv[2], i)) {
    snprintf(reply, reply_size, "ERR use channel 2, 3, or 4");
    return true;
  }
  if (argc == 3 && strcmp(argv[1], "get") == 0) {
    snprintf(reply, reply_size,
      "CH%d L%d=%u/%umV H%d=%u/%umV (trip/clear)", i + 2,
      cfg.enabled(i,ThresholdStore::ALARM_LOW),
      cfg.tripMilliVolts(i,ThresholdStore::ALARM_LOW),cfg.clearMilliVolts(i,ThresholdStore::ALARM_LOW),
      cfg.enabled(i,ThresholdStore::ALARM_HIGH),
      cfg.tripMilliVolts(i,ThresholdStore::ALARM_HIGH),cfg.clearMilliVolts(i,ThresholdStore::ALARM_HIGH));
    return true;
  }
  if ((argc == 3 || argc == 4) &&
      (strcmp(argv[1], "enable") == 0 || strcmp(argv[1], "disable") == 0)) {
    ThresholdStore::Kind kind = ThresholdStore::ALARM_LOW; // legacy default
    if (argc == 4 && !sensorIOKind(argv[3], kind)) {
      snprintf(reply, reply_size, "ERR use low or high");
      return true;
    }
    bool on = strcmp(argv[1], "enable") == 0;
    if (!cfg.setEnabled(i, kind, on)) snprintf(reply, reply_size, "ERR flash save");
    else snprintf(reply, reply_size, "OK CH%d %s %s saved", i + 2,
                  kind == ThresholdStore::ALARM_LOW ? "low" : "high",
                  on ? "enabled" : "disabled");
    return true;
  }
  if ((argc == 5 || argc == 6) && strcmp(argv[1], "set") == 0) {
    ThresholdStore::Kind kind = ThresholdStore::ALARM_LOW; // legacy 'set 2 V V'
    int start = 3;
    if (argc == 6) {
      if (!sensorIOKind(argv[3], kind)) {
        snprintf(reply, reply_size, "ERR use low or high");
        return true;
      }
      start = 4;
    }
    uint16_t trip = 0, clear = 0;
    if (!sensorIOMillivolts(argv[start], trip) ||
        !sensorIOMillivolts(argv[start + 1], clear) ||
        (kind == ThresholdStore::ALARM_LOW ? trip >= clear : trip <= clear)) {
      snprintf(reply, reply_size, "ERR LOW:trip<clear HIGH:trip>clear (0..26V)");
      return true;
    }
    if (!cfg.setLimits(i, kind, trip, clear)) snprintf(reply, reply_size, "ERR flash save");
    else snprintf(reply, reply_size, "OK CH%d %s trip=%umV clear=%umV saved", i+2,
            kind == ThresholdStore::ALARM_LOW ? "low" : "high", trip, clear);
    return true;
  }
  snprintf(reply, reply_size,
           "ERR threshold list/get/set/enable/disable/reset");
  return true;
}
