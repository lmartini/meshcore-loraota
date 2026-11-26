#pragma once

// Persistent INA3221 ALARM_LOW/ALARM_HIGH voltage alarms and RAK13001 relay settings.
// MeshCore v1.18.0; include after SensorMesh.h (defines FILESYSTEM and File).
// Compatible with the earlier v1 ThresholdStore.h using /thresh[01].bin.
// Each successful update is verified after writing the inactive flash slot.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

class ThresholdStore {
public:
  static constexpr int COUNT = 3;
  enum Kind : uint8_t { ALARM_LOW = 0, ALARM_HIGH = 1 };

  // Returns true if valid old/new settings were found. Migrates old v1 files.
  bool begin(FILESYSTEM* fs) {
    fs_ = fs;
    active_slot_ = -1;
    Config a{}, b{};
    bool was_old_a = false, was_old_b = false;
    bool va = readSlot(0, a, was_old_a);
    bool vb = readSlot(1, b, was_old_b);
    if (!va && !vb) {
      defaults(cfg_);
      return false;
    }
    if (va && vb) {
      active_slot_ = ((int32_t)(b.sequence - a.sequence) > 0) ? 1 : 0;
    } else {
      active_slot_ = vb ? 1 : 0;
    }
    cfg_ = (active_slot_ == 0) ? a : b;
    bool old = (active_slot_ == 0) ? was_old_a : was_old_b;
    if (old) {
      // Save to the other slot so the original remains available on power loss.
      (void)save(cfg_);  // failure leaves the in-memory migrated settings usable
    }
    return true;
  }

  bool enabled(int i) const { return enabled(i, ALARM_LOW); }  // legacy API
  bool enabled(int i, Kind k) const {
    return validIndex(i) && cfg_.alarm_enabled[k][i] != 0;
  }
  float lowVolts(int i) const { return tripVolts(i, ALARM_LOW); } // legacy API
  float clearVolts(int i) const { return clearVolts(i, ALARM_LOW); } // legacy API
  float tripVolts(int i, Kind k) const { return tripMilliVolts(i,k) / 1000.0f; }
  float clearVolts(int i, Kind k) const { return clearMilliVolts(i,k) / 1000.0f; }
  uint16_t tripMilliVolts(int i, Kind k) const {
    return validIndex(i) ? cfg_.trip_mV[k][i] : 0;
  }
  uint16_t clearMilliVolts(int i, Kind k) const {
    return validIndex(i) ? cfg_.clear_mV[k][i] : 0;
  }

  // ALARM_LOW: trip < clear. ALARM_HIGH: clear < trip. Range: 0 .. 26000 mV.
  bool setLimits(int i, uint16_t trip, uint16_t clear) {
    return setLimits(i, ALARM_LOW, trip, clear); // legacy API
  }
  bool setLimits(int i, Kind k, uint16_t trip, uint16_t clear) {
    if (!validIndex(i) || !validLimits(k, trip, clear)) return false;
    if (cfg_.trip_mV[k][i] == trip && cfg_.clear_mV[k][i] == clear) return true;
    Config next = cfg_;
    next.trip_mV[k][i] = trip;
    next.clear_mV[k][i] = clear;
    return save(next);
  }
  bool setEnabled(int i, bool on) { return setEnabled(i, ALARM_LOW, on); } // legacy API
  bool setEnabled(int i, Kind k, bool on) {
    if (!validIndex(i)) return false;
    if (enabled(i, k) == on) return true;
    Config next = cfg_;
    next.alarm_enabled[k][i] = on ? 1 : 0;
    return save(next);
  }

  bool relayEnabled() const { return cfg_.relay_enabled != 0; }
  bool relayOn() const { return cfg_.relay_on != 0; }
  bool setRelayEnabled(bool on) {
    if (relayEnabled() == on) return true;
    Config next = cfg_;
    next.relay_enabled = on ? 1 : 0;
    if (!on) next.relay_on = 0; // disabling also clears the stored ON state
    return save(next);
  }
  bool setRelayOn(bool on) {
    if (!relayEnabled()) return false;
    if (relayOn() == on) return true;
    Config next = cfg_;
    next.relay_on = on ? 1 : 0;
    return save(next);
  }

  // Resets only voltage thresholds, preserves relay enable and state.
  bool reset() {
    Config next{};
    defaults(next);
    next.relay_enabled = cfg_.relay_enabled;
    next.relay_on = cfg_.relay_on;
    return save(next);
  }

private:
  // Exact layout of the original 32-byte flash record.
  struct OldConfig {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint16_t low_mV[COUNT];
    uint16_t clear_mV[COUNT];
    uint8_t enabled[COUNT];
    uint8_t reserved2;
    uint32_t checksum;
  };
  static_assert(sizeof(OldConfig) == 32, "Unexpected legacy threshold layout");

  struct Config {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint16_t trip_mV[2][COUNT];
    uint16_t clear_mV[2][COUNT];
    uint8_t alarm_enabled[2][COUNT];
    uint8_t relay_enabled;
    uint8_t relay_on;
    uint8_t reserved2[4];
    uint32_t checksum;
  };
  static_assert(sizeof(Config) == 52, "Unexpected v2 threshold layout");
  static constexpr uint32_t MAGIC = 0x54485231UL;
  static constexpr uint16_t VERSION = 2;

  FILESYSTEM* fs_ = nullptr;
  Config cfg_{};
  int active_slot_ = -1;

  static bool validIndex(int i) { return i >= 0 && i < COUNT; }
  static bool validLimits(Kind k, uint16_t trip, uint16_t clear) {
    if (trip > 26000 || clear > 26000) return false;
    return k == ALARM_LOW ? trip < clear : trip > clear;
  }
  static const char* path(int slot) {
    return slot ? "/thresh1.bin" : "/thresh0.bin";
  }
  static uint32_t hash(const uint8_t* p, size_t n) {
    uint32_t h = 2166136261UL;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619UL;
    return h;
  }
  template <typename T> static uint32_t checksum(const T& c) {
    return hash(reinterpret_cast<const uint8_t*>(&c), offsetof(T, checksum));
  }
  static void defaults(Config& c) {
    memset(&c, 0, sizeof(c));
    c.magic = MAGIC;
    c.version = VERSION;
    c.trip_mV[ALARM_LOW][0] = 11500; c.clear_mV[ALARM_LOW][0] = 12000;
    c.trip_mV[ALARM_LOW][1] =  4700; c.clear_mV[ALARM_LOW][1] =  5000;
    c.trip_mV[ALARM_LOW][2] = 22000; c.clear_mV[ALARM_LOW][2] = 23000;
    c.trip_mV[ALARM_HIGH][0] = 14600; c.clear_mV[ALARM_HIGH][0] = 14100;
    c.trip_mV[ALARM_HIGH][1] =  5400; c.clear_mV[ALARM_HIGH][1] =  5200;
    c.trip_mV[ALARM_HIGH][2] = 25000; c.clear_mV[ALARM_HIGH][2] = 24000;
    // All alarms disabled; relay disabled and OFF.
    c.checksum = checksum(c);
  }
  static bool validate(const Config& c) {
    if (c.magic != MAGIC || c.version != VERSION || checksum(c) != c.checksum ||
        c.relay_enabled > 1 || c.relay_on > 1 || (!c.relay_enabled && c.relay_on)) return false;
    for (int i = 0; i < COUNT; ++i) {
      for (int k = 0; k < 2; ++k) {
        if (c.alarm_enabled[k][i] > 1 ||
            !validLimits(static_cast<Kind>(k), c.trip_mV[k][i], c.clear_mV[k][i])) return false;
      }
    }
    return true;
  }
  static bool validateOld(const OldConfig& c) {
    if (c.magic != MAGIC || c.version != 1 || checksum(c) != c.checksum) return false;
    for (int i = 0; i < COUNT; ++i) {
      if (c.enabled[i] > 1 || c.low_mV[i] >= c.clear_mV[i] || c.clear_mV[i] > 26000) return false;
    }
    return true;
  }

  bool readSlot(int slot, Config& out, bool& old) {
    old = false;
    if (!fs_ || !fs_->exists(path(slot))) return false;
#if defined(ESP32) || defined(RP2040_PLATFORM)
    File f = fs_->open(path(slot), "r");
#else
    File f = fs_->open(path(slot), FILE_O_READ);
#endif
    if (!f) return false;
    size_t size = f.size();
    if (size == sizeof(Config)) {
      bool ok = f.read(reinterpret_cast<uint8_t*>(&out), sizeof(out)) == sizeof(out);
      f.close();
      return ok && validate(out);
    }
    if (size == sizeof(OldConfig)) {
      OldConfig prev{};
      bool ok = f.read(reinterpret_cast<uint8_t*>(&prev), sizeof(prev)) == sizeof(prev);
      f.close();
      if (!ok || !validateOld(prev)) return false;
      defaults(out);
      out.sequence = prev.sequence;
      for (int i = 0; i < COUNT; ++i) {
        out.trip_mV[ALARM_LOW][i] = prev.low_mV[i];
        out.clear_mV[ALARM_LOW][i] = prev.clear_mV[i];
        out.alarm_enabled[ALARM_LOW][i] = prev.enabled[i];
      }
      out.checksum = checksum(out);
      old = true;
      return true;
    }
    f.close();
    return false;
  }

  bool save(Config next) {
    if (!fs_) return false;
    next.magic = MAGIC;
    next.version = VERSION;
    next.sequence = cfg_.sequence + 1;
    next.checksum = checksum(next);

    const int target = (active_slot_ == 0) ? 1 : 0;
    const char* filename = path(target);
    if (fs_->exists(filename) && !fs_->remove(filename)) return false;
#if defined(ESP32) || defined(RP2040_PLATFORM)
    File f = fs_->open(filename, "w");
#else
    File f = fs_->open(filename, FILE_O_WRITE);
#endif
    if (!f) return false;
    bool ok = f.write(reinterpret_cast<const uint8_t*>(&next), sizeof(next)) == sizeof(next);
    f.close();
    if (!ok) return false;

    Config checked{};
    bool old = false;
    if (!readSlot(target, checked, old) || old ||
        memcmp(&checked, &next, sizeof(next)) != 0) return false;
    cfg_ = next;
    active_slot_ = target;
    return true;
  }
};
