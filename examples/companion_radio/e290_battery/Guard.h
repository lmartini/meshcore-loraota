#pragma once
// E290 adapter for the v3.6 RAK battery settings/CLI and verified dual records.
// NVS is independent of the companion SPIFFS and the exported OTA FAT volume.
#include <Arduino.h>
#include <MeshCore.h>
#include <Preferences.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifdef E290_REPEATER
#include <helpers/INA3221Battery.h>
#endif

class E290BatteryGuard {
public:
  struct Settings {
    uint16_t warning_mv = 3500;
    uint16_t shutdown_mv = 3000;
    uint16_t recovery_mv = 3800;
    uint16_t enabled = 1;
    uint32_t check_seconds = 300;
    uint32_t delay_seconds = 600;
#ifdef E290_REPEATER
    uint8_t channel = 0;
    uint8_t address = 0x40;
    uint16_t reserved = 0;
#endif
  };

  explicit E290BatteryGuard(mesh::MainBoard& b) : board_(b) {}
  bool begin() {
    config_ = Settings{};
    low_count_ = 0;
    slot_ = -1;
    sequence_ = 0;
    last_check_ = millis();  // first regular check after 300s, not during cold boot
    Record a{}, b{};
    const bool va = read(0, a), vb = read(1, b);
    if (!va && !vb) return false;
    slot_ = va && vb ? ((int32_t)(b.sequence - a.sequence) > 0 ? 1 : 0) : (vb ? 1 : 0);
    const Record& selected = slot_ ? b : a;
    config_ = selected.cfg;
    sequence_ = selected.sequence;
    return true;
  }
  const Settings& settings() const { return config_; }

#ifdef E290_REPEATER
  bool externalSource() const { return config_.channel != 0; }
  struct Sample {
    uint16_t mv;
    bool external;
    Settings limits;
  };
  Sample sample() {
    uint16_t mv;
    if (!externalSource()) return {board_.getBattMilliVolts(), false, config_};
    if (ina3221_battery::read(config_.address, config_.channel, mv))
      return {mv, true, config_};
    // Do not apply LTO thresholds to the CPU ADC or overwrite saved settings.
    Serial.println("Battery: INA3221 unavailable; using CPU fallback");
    Settings cpu;
    cpu.recovery_mv = 3300;
    cpu.delay_seconds = 0;
    return {board_.getBattMilliVolts(), false, cpu};
  }
  bool confirming() const { return low_count_ != 0; }
#endif

  // Nonblocking confirmation keeps LoRa/GFSK ACK handling responsive.
  bool poll() {
    if (!config_.enabled) { low_count_ = 0; return false; }
    const uint32_t now = millis();
    const uint32_t interval = low_count_ ? 250UL : config_.check_seconds * 1000UL;
    if ((uint32_t)(now - last_check_) < interval) return false;
    last_check_ = now;
#ifdef E290_REPEATER
    const auto reading = sample();
    if (reading.external != last_external_) low_count_ = 0;
    last_external_ = reading.external;
    const uint16_t mv = reading.mv;
    const Settings& limits = reading.limits;
    const bool usable = reading.external || (mv >= 1000 && mv <= 5000);
#else
    const uint16_t mv = board_.getBattMilliVolts();
    const Settings& limits = config_;
    const bool usable = mv >= 1000 && mv <= 5000;
#endif
    if (!usable || mv >= limits.shutdown_mv) {
      if (!low_count_ && usable && mv < limits.warning_mv)
        Serial.printf("Battery: warning %u mV (limit %u mV)\n", mv, limits.warning_mv);
      low_count_ = 0;
      return false;
    }
    if (!low_count_) Serial.printf("Battery: low %u mV; confirming cutoff\n", mv);
    if (++low_count_ < 3) return false;
    low_count_ = 0;
    return true;
  }

  bool handleCommand(const char* command, char* reply, size_t reply_len = 160) {
    if (strncmp(command, "battery", 7) != 0 ||
        (command[7] && command[7] != '.' && command[7] != ' ')) return false;
    const char* key = command + 7;
#ifdef E290_REPEATER
    if (!strcmp(key, " config")) {
      snprintf(reply, reply_len, "configured=%s ch=%u addr=0x%02X enabled=%u warn=%u off=%u recover=%u check=%lus delay=%lus",
        externalSource() ? "ina3221" : "cpu", config_.channel, config_.address,
        config_.enabled, config_.warning_mv, config_.shutdown_mv, config_.recovery_mv,
        (unsigned long)config_.check_seconds, (unsigned long)config_.delay_seconds);
      return true;
    }
    if (!*key || !strcmp(key, " status") || !strcmp(key, ".status") || !strcmp(key, " get")) {
      const auto reading = sample();
      const auto& limits = reading.limits;
      snprintf(reply, reply_len, "battery=%umV source=%s ch=%u addr=0x%02X enabled=%u warn=%u off=%u recover=%u check=%lus delay=%lus",
        reading.mv, reading.external ? "ina3221" : externalSource() ? "cpu-fallback" : "cpu",
        config_.channel, config_.address, config_.enabled, limits.warning_mv,
        limits.shutdown_mv, limits.recovery_mv, (unsigned long)config_.check_seconds,
        (unsigned long)limits.delay_seconds);
      return true;
    }
#else
    if (!*key || !strcmp(key, " status") || !strcmp(key, ".status") ||
        !strcmp(key, " get")) {
      snprintf(reply, reply_len, "battery=%umV enabled=%u warn=%u off=%u recover=%u check=%lus delay=%lus",
        board_.getBattMilliVolts(), config_.enabled, config_.warning_mv,
        config_.shutdown_mv, config_.recovery_mv,
        (unsigned long)config_.check_seconds, (unsigned long)config_.delay_seconds);
      return true;
    }
#endif
    if (!strcmp(key, " reset")) {
      Settings defaults{};
      snprintf(reply, reply_len, commit(defaults) ? "OK battery defaults saved" : "ERR battery flash save");
      return true;
    }
    const char* arg = nullptr;
    Settings next = config_;
    uint32_t value = 0;
#ifdef E290_REPEATER
    if (!strncmp(key, ".source ", 8)) {
      arg = key + 8;
      if (!strcmp(arg, "cpu")) next.channel = 0;
      else {
        uint32_t values[2] = {0, Settings{}.address};
        const int count = !strncmp(arg, "ina3221 ", 8) ? parseArgs(arg + 8, values, 2) : -1;
        const uint32_t ch = values[0], addr = values[1];
        if (count < 1 || ch < 1 || ch > 3 || addr < 0x40 || addr > 0x43) {
          snprintf(reply, reply_len, "ERR battery.source cpu|ina3221 <1..3> [0x40..0x43]"); return true;
        }
        next.channel = ch; next.address = addr;
      }
    } else if (!strncmp(key, ".limits ", 8)) {
      uint32_t values[3];
      if (parseArgs(key + 8, values, 3) != 3 ||
          values[0] > 26000 || values[1] > 26000 || values[2] > 26000) {
        snprintf(reply, reply_len, "ERR battery.limits <warn_mV> <off_mV> <recover_mV>"); return true;
      }
      next.warning_mv = values[0]; next.shutdown_mv = values[1]; next.recovery_mv = values[2];
    } else
#endif
    if (!strncmp(key, ".protect ", 9)) {
      arg = key + 9;
      if (!strcmp(arg, "on")) next.enabled = 1;
      else if (!strcmp(arg, "off")) next.enabled = 0;
      else { snprintf(reply, reply_len, "ERR battery.protect on|off"); return true; }
    } else {
      struct Field { const char* prefix; uint8_t which; };
      static const Field fields[] = {
        {".warn ", 0}, {".shutdown ", 1}, {".recover ", 2},
        {".check.interval ", 3}, {".recovery.delay ", 4}
      };
      bool found = false;
      for (auto &f : fields) {
        const size_t len = strlen(f.prefix);
        if (strncmp(key, f.prefix, len) != 0) continue;
        arg = key + len;
        found = true;
        if (!parseUint(arg, value) || (f.which <= 2 && value > 65535)) {
          snprintf(reply, reply_len, "ERR battery numeric value");
          return true;
        }
        switch (f.which) {
          case 0: next.warning_mv = (uint16_t)value; break;
          case 1: next.shutdown_mv = (uint16_t)value; break;
          case 2: next.recovery_mv = (uint16_t)value; break;
          case 3: next.check_seconds = value; break;
          case 4: next.delay_seconds = value; break;
        }
        break;
      }
      if (!found) {
#ifdef E290_REPEATER
        snprintf(reply, reply_len, "ERR battery: status/config/reset/source/limits/protect/warn/shutdown/recover/check.interval/recovery.delay");
#else
        snprintf(reply, reply_len, "ERR battery: status/reset/protect/warn/shutdown/recover/check.interval/recovery.delay");
#endif
        return true;
      }
    }
    if (!valid(next)) {
#ifdef E290_REPEATER
      snprintf(reply, reply_len, "ERR battery limits: CPU off 2500..3500; INA off 500..25800; recover >= off+200; check 60..3600; delay 0..7200");
#else
      snprintf(reply, reply_len, "ERR limits: off 2500..3500; recover >=max(off+200,3300)..4200; check 60..3600; delay 0..7200");
#endif
    } else if (!commit(next)) {
      snprintf(reply, reply_len, "ERR battery flash save");
    } else {
      snprintf(reply, reply_len, "OK battery settings saved");
    }
    return true;
  }

private:
  struct Record {
    uint32_t magic;
    uint32_t version;
    uint32_t sequence;
    Settings cfg;
    uint32_t checksum;
  };
  static constexpr uint32_t MAGIC = 0x42505431UL; // BPT1
  static constexpr uint32_t VERSION = 1;
#ifdef E290_REPEATER
  bool last_external_ = false;
  static const char* storageName() { return "e290rbat"; }
  static_assert(sizeof(Settings) == 20 && sizeof(Record) == 36, "Repeater battery record changed");
#else
  static const char* storageName() { return "e290bat"; }
  static_assert(sizeof(Settings) == 16, "Battery settings must be 16 bytes");
  static_assert(sizeof(Record) == 32, "Battery record must be 32 bytes");
#endif
  mesh::MainBoard& board_;
  uint8_t low_count_ = 0;
  Settings config_{};
  uint32_t last_check_ = 0;
  uint32_t sequence_ = 0;
  int slot_ = -1;
  static const char* path(int slot) { return slot ? "cfg1" : "cfg0"; }
#ifdef E290_REPEATER
  static bool valid(const Settings& s) {
    const bool voltage_ok = s.channel ?
      (s.shutdown_mv >= 500 && s.shutdown_mv <= 25800 &&
       s.warning_mv >= s.shutdown_mv && s.warning_mv <= 26000 &&
       s.recovery_mv >= s.shutdown_mv + 200 && s.recovery_mv <= 26000) :
      (s.shutdown_mv >= 2500 && s.shutdown_mv <= 3500 &&
       s.warning_mv >= s.shutdown_mv && s.warning_mv <= 4200 &&
       s.recovery_mv >= 3300 && s.recovery_mv >= s.shutdown_mv + 200 && s.recovery_mv <= 4200);
    return voltage_ok && s.enabled <= 1 && s.channel <= 3 &&
      s.address >= 0x40 && s.address <= 0x43 && s.reserved == 0 &&
      s.check_seconds >= 60 && s.check_seconds <= 3600 && s.delay_seconds <= 7200;
  }
  static int parseArgs(const char* text, uint32_t* values, int capacity) {
    int count = 0;
    while (*text) {
      while (*text == ' ') ++text;
      if (!*text) break;
      if (count == capacity || *text < '0' || *text > '9') return -1;
      char* end = nullptr;
      const int base = text[0] == '0' && (text[1] == 'x' || text[1] == 'X') ? 16 : 10;
      const unsigned long n = strtoul(text, &end, base);
      if (end == text || (*end && *end != ' ') || n > 100000UL) return -1;
      values[count++] = n; text = end;
    }
    return count;
  }
#else
  static bool valid(const Settings& s) {
    return s.enabled <= 1 && s.shutdown_mv >= 2500 && s.shutdown_mv <= 3500 &&
      s.warning_mv >= s.shutdown_mv && s.warning_mv <= 4200 &&
      s.recovery_mv >= 3300 && s.recovery_mv >= s.shutdown_mv + 200 &&
      s.recovery_mv <= 4200 && s.check_seconds >= 60 &&
      s.check_seconds <= 3600 && s.delay_seconds <= 7200;
  }
#endif
  static bool parseUint(const char* txt, uint32_t& value) {
    if (!txt || !*txt || *txt < '0' || *txt > '9') return false;
    char* end = nullptr;
    unsigned long n = strtoul(txt, &end, 10);
    if (*end || n > 100000UL) return false;
    value = (uint32_t)n;
    return true;
  }
  static uint32_t checksum(const Record& rec) {
    const uint8_t* b = (const uint8_t*)&rec;
    uint32_t h = 2166136261UL;
    for (size_t i = 0; i < offsetof(Record, checksum); ++i) h = (h ^ b[i]) * 16777619UL;
    return h;
  }
  bool read(int slot, Record& rec) {
    Preferences nv;
    if (!nv.begin(storageName(), true)) return false;
    const bool ok = nv.getBytesLength(path(slot)) == sizeof(rec) &&
                    nv.getBytes(path(slot), &rec, sizeof(rec)) == sizeof(rec);
    nv.end();
    return ok && rec.magic == MAGIC && rec.version == VERSION &&
           valid(rec.cfg) && rec.checksum == checksum(rec);
  }
  bool commit(const Settings& cfg) {
    if (!valid(cfg)) return false;
    Record rec{};
    rec.magic = MAGIC; rec.version = VERSION;
    rec.sequence = sequence_ + 1; rec.cfg = cfg;
    rec.checksum = checksum(rec);
    const int target = slot_ == 0 ? 1 : 0;
    Preferences nv;
    if (!nv.begin(storageName(), false)) return false;
    const bool written = nv.putBytes(path(target), &rec, sizeof(rec)) == sizeof(rec);
    nv.end();
    Record verified{};
    if (!written || !read(target, verified) || memcmp(&rec, &verified, sizeof(rec))) return false;
    config_ = cfg; sequence_ = rec.sequence; slot_ = target;
    low_count_ = 0; last_check_ = millis();
    return true;
  }
};
