#pragma once

// Runtime protection for battery-powered nRF52840 repeaters/sensors.
// Compiled only when RUNTIME_BATTERY_PROTECTION is selected by a board profile.
// This header is included after InternalFileSystem.h (defines FILESYSTEM and File).
#if defined(NRF52_PLATFORM) && defined(NRF52_POWER_MANAGEMENT) && defined(RUNTIME_BATTERY_PROTECTION)
#include <Arduino.h>
#include <helpers/INA3221Battery.h>
#include <helpers/NRF52Board.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

class RuntimeBatteryGuard {
public:
  struct Settings {
    uint16_t warning_mv = 3500;
    uint16_t shutdown_mv = 3000;
    uint16_t recovery_mv = 3800;
    uint16_t enabled = 1;
    uint32_t check_seconds = 300;
    uint32_t delay_seconds = 600;
    uint8_t channel = 0; // 0 = CPU ADC; 1..3 = INA3221 physical channel
    uint8_t address = 0x40;
    uint16_t reserved = 0;
  };

  explicit RuntimeBatteryGuard(NRF52Board& b) : board_(b) {}
  bool begin(FILESYSTEM* fs) {
    fs_ = fs;
    config_ = Settings{};
    cpu_fallback_ = false;
    slot_ = -1;
    sequence_ = 0;
    last_check_ = millis();  // runtime interval starts here; INA boot recovery checks immediately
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
  bool externalSource() const { return config_.channel != 0; }
  void setMonitorPower(void (*prepare)()) { prepare_monitor_ = prepare; }
  uint16_t voltage() {
    if (!externalSource()) { cpu_fallback_ = false; return board_.getBattMilliVolts(); }
    if (prepare_monitor_) prepare_monitor_();
    uint16_t mv = 0;
    const bool available = ina3221_battery::read(config_.address, config_.channel, mv);
    if (cpu_fallback_ == available)
      Serial.println(available ? "Battery: INA3221 restored" : "Battery: INA3221 unavailable; using CPU voltage");
    cpu_fallback_ = !available;
    return available ? mv : board_.getBattMilliVolts();
  }
  bool usingCPUFallback() const { return cpu_fallback_; }
  uint16_t activeWarning() const { return cpu_fallback_ ? 3500 : config_.warning_mv; }
  uint16_t activeCutoff() const { return cpu_fallback_ ? 3000 : config_.shutdown_mv; }
  // Re-evaluate before each radio initialization, including radio retry loops.
  void beforeRadio(void (*feedWatchdog)()) {
    if (externalSource()) waitForRecovery(feedWatchdog);
  }

  // Call after board.begin*() has restored the shutdown reason and before radio_init().
  // Solar panels may wake LPCOMP at 3.1-3.5V: do NOT start the radio until
  // recovery voltage has held for the configured charging period.
  void waitForRecovery(void (*feedWatchdog)()) {
    if (!config_.enabled) return;
    if (!externalSource() && (board_.getShutdownReason() != SHUTDOWN_REASON_LOW_VOLTAGE
        || board_.isExternalPowered())) return;
    // INA mode always qualifies recovery after cold power loss/reset. No ADC
    // comparator wake: the boost output says nothing about the cell.
    // If the INA is missing, CPU fallback explicitly favors availability.

    Serial.printf("Battery: qualifying recovery; require %u mV for %lu s\n",
       config_.recovery_mv, (unsigned long)config_.delay_seconds);
    // In particular, do not let an attached SX1262 draw power in the
    // pre-radio recovery phase (RAK startup already holds reset low).
#ifdef P_LORA_RESET
    digitalWrite(P_LORA_RESET, LOW);
    pinMode(P_LORA_RESET, OUTPUT);
#endif
    // Use native RTOS ticks, as in RadioStartup: converting the 1024-Hz
    // tick counter to millis() before subtraction can break at tick wrap.
    // Convert whole seconds: pdMS_TO_TICKS(7200000) can overflow its
    // 32-bit intermediate at 1024 Hz for the maximum two-hour setting.
    const TickType_t hold_ticks = config_.delay_seconds * pdMS_TO_TICKS(1000UL);
    TickType_t stable_since = 0;
    bool stable = false;
    for (;;) {
      if (feedWatchdog) feedWatchdog();
      // Sample immediately on entry and every time this recovery task wakes.
      // The hold timer never gates ADC sampling or USB detection.
      const uint16_t mv = voltage();
      if (cpu_fallback_) {
        // Match the CPU radio startup gate, without imposing LTO thresholds
        // or a charge-hold delay on the regulated/boosted supply. Reprobe INA
        // on every wake if CPU voltage is also too low to start.
        stable = false;
        if (mv > 3300 && mv <= 5000) return;
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }
      if (!externalSource() && board_.isExternalPowered()) {
        Serial.printf("Battery: USB power detected at %u mV; continuing startup\n", mv);
        return;
      }
      const TickType_t now = xTaskGetTickCount();
      if (mv != INVALID_MV && mv >= config_.recovery_mv && mv <= (externalSource() ? 26000 : 5000)) {
        if (!stable) { stable_since = now; stable = true; }
        if ((TickType_t)(now - stable_since) >= hold_ticks) {
          Serial.printf("Battery: recovered at %u mV; continuing startup\n", mv);
          return;
        }
      } else {
        if (stable)
          Serial.printf("Battery: recovery hold restarted at %u mV (require %u mV)\n",
                        mv, config_.recovery_mv);
        stable = false;
      }
      // Tickless System ON sleep; recheck voltage/USB and feed watchdogs
      // after each one-second wait. Sensors and MeshCore are not initialized.
      vTaskDelay(pdMS_TO_TICKS(1000));
    }
  }

  void poll() {
    if (!config_.enabled || (!externalSource() && board_.isExternalPowered())) return;
    const uint32_t now = millis();
    if ((uint32_t)(now - last_check_) < config_.check_seconds * 1000UL) return;
    last_check_ = now;
    const uint16_t first = voltage();
    const bool fallback = cpu_fallback_;
    if ((!externalSource() || fallback) &&
        (first < 1000 || first > 5000 || board_.isExternalPowered())) return;
    const uint16_t warning = activeWarning(), cutoff = activeCutoff();
    if (first < warning)
      Serial.printf("Battery: warning %u mV (limit %u mV)\n", first, warning);
    if (first >= cutoff) return;
    // Confirm three samples from the SAME source. Hotplug must never mix
    // LTO millivolts with the boosted/CPU supply's millivolts or thresholds.
    delay(250);
    const uint16_t second = voltage();
    if (cpu_fallback_ != fallback) return;
    delay(250);
    const uint16_t third = voltage();
    if (cpu_fallback_ != fallback) return;
    if (fallback && (second < 1000 || second > 5000 || third < 1000 ||
                     third > 5000 || board_.isExternalPowered())) return;
    if (externalSource()) {
      if (second < cutoff && third < cutoff) {
        // Reset into the pre-radio SYSTEMON recovery loop. Never enter
        // SYSTEMOFF: LPCOMP only sees the boosted voltage, not the LTO cell.
        // No flash write is needed: every INA boot qualifies recovery.
#ifdef P_LORA_RESET
        digitalWrite(P_LORA_RESET, LOW);
        pinMode(P_LORA_RESET, OUTPUT);
#endif
        NVIC_SystemReset();
      }
      return;
    }
    if (second >= 1000 && third >= 1000 &&
        second < config_.shutdown_mv && third < config_.shutdown_mv) {
      Serial.printf("Battery: critical %u/%u/%u mV, entering SYSTEMOFF\n",
                    first, second, third);
      board_.shutdownForLowBattery(); // board-specific rail shutdown + LPCOMP wake
    }
  }

  bool handleCommand(const char* command, char* reply, size_t reply_len = 160) {
    if (strncmp(command, "battery", 7) != 0 ||
        (command[7] && command[7] != '.' && command[7] != ' ')) return false;
    const char* key = command + 7;
    if (!strcmp(key, " config")) {
      snprintf(reply, reply_len, "configured=%s ch=%u addr=0x%02X enabled=%u warn=%u off=%u recover=%u check=%lus delay=%lus",
        externalSource() ? "ina3221" : "cpu", config_.channel, config_.address,
        config_.enabled, config_.warning_mv, config_.shutdown_mv, config_.recovery_mv,
        (unsigned long)config_.check_seconds, (unsigned long)config_.delay_seconds);
      return true;
    }
    if (!*key || !strcmp(key, " status") || !strcmp(key, ".status") ||
        !strcmp(key, " get")) {
      const uint16_t mv = voltage();
      const bool showFallback = cpu_fallback_;
      char value[16];
      if (mv == INVALID_MV) strcpy(value, "unavailable");
      else snprintf(value, sizeof(value), "%umV", mv);
      snprintf(reply, reply_len, "battery=%s source=%s ch=%u addr=0x%02X enabled=%u warn=%u off=%u recover=%u check=%lus delay=%lus",
        value, showFallback ? "cpu-fallback" : (externalSource() ? "ina3221" : "cpu"),
        config_.channel, config_.address, config_.enabled, showFallback ? 3500 : config_.warning_mv,
        showFallback ? 3000 : config_.shutdown_mv, showFallback ? 3300 : config_.recovery_mv,
        (unsigned long)config_.check_seconds, showFallback ? 0UL : (unsigned long)config_.delay_seconds);
      return true;
    }
    if (!strcmp(key, " reset")) {
      Settings defaults{};
      snprintf(reply, reply_len, commit(defaults) ? "OK battery defaults saved" : "ERR battery flash save");
      return true;
    }
    const char* arg = nullptr;
    Settings next = config_;
    uint32_t value = 0;
    if (!strncmp(key, ".source ", 8)) {
      arg = key + 8;
      if (!strcmp(arg, "cpu")) next.channel = 0;
      else {
        uint32_t values[2] = {0, 0x40};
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
    } else if (!strncmp(key, ".protect ", 9)) {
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
        snprintf(reply, reply_len, "ERR battery: status/config/reset/source/limits/protect/warn/shutdown/recover/check.interval/recovery.delay");
        return true;
      }
    }
    if (!valid(next)) {
      snprintf(reply, reply_len, "ERR limits: CPU off 2500..3500 recover 3300..4200; INA off 500..25800 recover off+200..26000; check 60..3600 delay 0..7200");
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
  static constexpr uint32_t VERSION = 2;
  static constexpr uint16_t INVALID_MV = 65535;
  bool cpu_fallback_ = false;
  void (*prepare_monitor_)() = nullptr;
  static_assert(sizeof(Settings) == 20, "Battery settings must be 16 bytes");
  static_assert(sizeof(Record) == 36, "Battery record must be 36 bytes");
  NRF52Board& board_;
  FILESYSTEM* fs_ = nullptr;
  Settings config_{};
  uint32_t last_check_ = 0;
  uint32_t sequence_ = 0;
  int slot_ = -1;
  static const char* path(int slot) { return slot ? "/batp1.bin" : "/batp0.bin"; }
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
    if (!fs_ || !fs_->exists(path(slot))) return false;
    File file = fs_->open(path(slot), FILE_O_READ);
    if (!file) return false;
    if (file.size() == 32) {
      // v1 settings contain the same first 16 bytes, followed by checksum.
      // Validate the ORIGINAL bytes before expanding with CPU defaults.
      uint32_t old[8]{};
      bool ok = file.read(old, sizeof(old)) == (int)sizeof(old);
      file.close();
      uint32_t hash = 2166136261UL;
      const uint8_t* bytes = (const uint8_t*)old;
      for (size_t i = 0; i < 28; ++i) hash = (hash ^ bytes[i]) * 16777619UL;
      if (!ok || old[0] != MAGIC || old[1] != 1 || old[7] != hash) return false;
      rec = Record{}; rec.magic = MAGIC; rec.version = VERSION; rec.sequence = old[2];
      memcpy((uint8_t*)&rec.cfg, bytes + 12, 16);
      rec.checksum = checksum(rec);
      return valid(rec.cfg);
    }
    bool ok = file.size() == sizeof(rec) && file.read(&rec, sizeof(rec)) == (int)sizeof(rec);
    file.close();
    return ok && rec.magic == MAGIC && rec.version == VERSION &&
           valid(rec.cfg) && rec.checksum == checksum(rec);
  }

  bool commit(const Settings& cfg) {
    if (!fs_ || !valid(cfg)) return false;
    Record rec{};
    rec.magic = MAGIC; rec.version = VERSION;
    rec.sequence = sequence_ + 1;
    rec.cfg = cfg;
    rec.checksum = checksum(rec);
    const int target = slot_ == 0 ? 1 : 0;
    if (fs_->exists(path(target)) && !fs_->remove(path(target))) return false;
    File file = fs_->open(path(target), FILE_O_WRITE);
    if (!file) return false;
    const bool written = file.write((const uint8_t*)&rec, sizeof(rec)) == sizeof(rec);
    file.close();
    Record verified{};
    if (!written || !read(target, verified) ||
        memcmp(&rec, &verified, sizeof(rec))) return false;
    config_ = cfg;
    sequence_ = rec.sequence;
    slot_ = target;
    last_check_ = millis();
    return true;
  }
};
#endif
