#pragma once
#include <Arduino.h>
#include <CayenneLPP.h>
#include <helpers/SensorManager.h>
#include <helpers/sensors/LPPDataHelpers.h>
#include <math.h>
#include <stdio.h>

// Local display cache; never uses the MCU temperature as ambient temperature.
class RoomEnvironment {
  float temperature = NAN, humidity = NAN, pressure = NAN, altitude = NAN;
  uint32_t lastSample = 0;
  bool sampled = false;
public:
  void update(SensorManager& sensors, uint32_t now) {
    if (sampled && uint32_t(now - lastSample) < 30000UL) return;
    sampled = true;
    lastSample = now;
    CayenneLPP data(255);
    sensors.querySensors(TELEM_PERM_ENVIRONMENT, data);
    decode(data.getBuffer(), data.getSize());
  }

  void decode(const uint8_t* data, size_t length) {
    temperature = humidity = pressure = altitude = NAN;
    for (size_t pos = 0; pos + 2 <= length;) {
      const uint8_t channel = data[pos++];
      const uint8_t type = data[pos++];
      // Standard Cayenne humidity is ONE byte; the legacy helper's size
      // table lists two, although its readRelativeHumidity() reads one.
      const size_t size = type == LPP_RELATIVE_HUMIDITY ? 1 : LPPData::getDataSize(type);
      if (!channel || type == LPP_POLYLINE || pos + size > length) break;
      if (channel > TELEM_CHANNEL_SELF) {
        if (type == LPP_TEMPERATURE && isnan(temperature))
          temperature = LPPData::getFloat(data + pos, 2, 10, true);
        else if (type == LPP_RELATIVE_HUMIDITY && isnan(humidity))
          humidity = LPPData::getFloat(data + pos, 1, 2, false);
        else if (type == LPP_BAROMETRIC_PRESSURE && isnan(pressure))
          pressure = LPPData::getFloat(data + pos, 2, 10, false);
        else if (type == LPP_ALTITUDE && isnan(altitude))
          altitude = LPPData::getFloat(data + pos, 2, 1, true);
      }
      pos += size;
    }
  }

  void format(char* output, size_t size, bool compact) const {
    char t[16] = "--", h[16] = "--", p[16] = "--", a[16] = "--";
    if (isfinite(temperature)) snprintf(t, sizeof(t), compact ? "%.0f" : "%.1f", temperature * 1.8f + 32.0f);
    if (isfinite(humidity)) snprintf(h, sizeof(h), "%.0f", humidity);
    if (isfinite(pressure)) snprintf(p, sizeof(p), "%.2f", pressure * 0.029529983f);
    if (isfinite(altitude)) snprintf(a, sizeof(a), "%.0f", altitude * 3.2808399f);
    if (compact) snprintf(output, size, "T%sF H%s%% P%s Alt%sft", t, h, p, a);
    else snprintf(output, size, "T: %s F, H: %s%% RH, P: %s inHg, Alt: %s ft", t, h, p, a);
  }
};
