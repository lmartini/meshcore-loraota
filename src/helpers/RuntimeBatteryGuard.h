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

// Early reset snapshot, before pwrmgtInit() clears RESETREAS.
extern uint32_t g_nrf52_reset_reason;

class RuntimeBatteryGuard {
public:
#if defined(EBYTE_E22_900M33S)
  // The E22 repeater uses a boosted 5 V rail, not the CPU battery ADC.
  // Match the INA3221 telemetry address (including its upstream default).
#ifdef TELEM_INA3221_ADDRESS
  static constexpr uint8_t kE22BatteryAddress = TELEM_INA3221_ADDRESS;
#else
  static constexpr uint8_t kE22BatteryAddress = 0x42;
#endif
  static_assert(kE22BatteryAddress >= 0x40 && kE22BatteryAddress <= 0x43,
                "Invalid INA3221 address");
#endif
  struct Settings {
    uint16_t warning_mv = 3500;
    uint16_t shutdown_mv = 3000;
    uint16_t recovery_mv = 3800;
#if defined(EBYTE_E22_900M33S)
    uint16_t enabled = 0; // Disabled until explicitly enabled with battery.protect on.
#else
    uint16_t enabled = 1;
#endif
    uint32_t check_seconds = 300;
    uint32_t delay_seconds = 600;
#if defined(EBYTE_E22_900M33S)
    uint8_t channel = 2; // physical CH2: 1S battery
    uint8_t address = kE22BatteryAddress;
#else
    uint8_t channel = 0; // 0 = CPU ADC; 1..3 = INA3221 physical channel
    uint8_t address = 0x40;
#endif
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
#if defined(EBYTE_E22_900M33S)
    cpu_fallback_ = false;
    if (prepare_monitor_) prepare_monitor_();
    uint16_t mv = 0;
    // Reject missing sensors and voltages implausible for a 1S cell.
    return ina3221_battery::read(kE22BatteryAddress, 2, mv) && mv <= 4500
        ? mv : INVALID_MV;
#else
    if (!externalSource()) { cpu_fallback_ = false; return board_.getBattMilliVolts(); }
    if (prepare_monitor_) prepare_monitor_();
    uint16_t mv = 0;
    const bool available = ina3221_battery::read(config_.address, config_.channel, mv);
    if (cpu_fallback_ == available)
      Serial.println(available ? "Battery: INA3221 restored" : "Battery: INA3221 unavailable; using CPU voltage");
    cpu_fallback_ = !available;
    return available ? mv : board_.getBattMilliVolts();
#endif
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
    if (!config_.enabled) {
#if defined(EBYTE_E22_900M33S)
      // Missing monitoring hardware must not prevent startup, even on a
      // fresh device whose protection has never been enabled.
      if (voltage() == INVALID_MV) warnE22MissingBattery();
#endif
      return;
    }
    if (externalSource()) { waitForExternalRecovery(feedWatchdog); return; }
    if (!externalSource() && (board_.getShutdownReason() != SHUTDOWN_REASON_LOW_VOLTAGE
        || board_.isExternalPowered())) return;
    // CPU ADC recovery path. External INA sources are handled above.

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
    TickType_t hold_ticks = config_.delay_seconds * pdMS_TO_TICKS(1000UL);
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
    if (externalSource()) { pollExternalBattery(); return; }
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
    if (!strcmp(key, " recovery")) {
      snprintf(reply, reply_len,
        "fs=%u lock=%u active=%u phase=%s mv=%u elapsed=%lus restarts=%lu clearfail=%lu uptime=%lus reset=0x%lX",
        fs_ != nullptr, recoveryLocked(), recovery_active_, recovery_phase_,
        recovery_mv_, (unsigned long)recovery_elapsed_, (unsigned long)recovery_restarts_,
        (unsigned long)recovery_clear_failures_, (unsigned long)(millis()/1000UL),
        (unsigned long)g_nrf52_reset_reason);
      return true;
    }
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
#if defined(EBYTE_E22_900M33S)
    if (next.channel != 2 || next.address != kE22BatteryAddress) {
      snprintf(reply, reply_len, "ERR E22 requires INA3221 CH2 at compiled address 0x%02X",
               (unsigned)kE22BatteryAddress);
      return true;
    }
#endif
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
  // RAM-only diagnostics; never change thresholds or persisted lock semantics.
  bool recovery_active_ = false;
  const char* recovery_phase_ = "not-entered";
  uint16_t recovery_mv_ = INVALID_MV;
  uint32_t recovery_elapsed_ = 0, recovery_restarts_ = 0, recovery_clear_failures_ = 0;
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
  // MESHCORE_PERSISTENT_EXTERNAL_RECOVERY
  // Existence is the lockout: even a truncated marker must not unlock the radio.
  // Keep it separate from the versioned battery settings records.
  static const char* recoveryPath() { return "/batlock.bin"; }
  bool recoveryLocked() const { return fs_ && fs_->exists(recoveryPath()); }
  bool latchExternalRecovery() {
    if (!fs_) return false;
    if (recoveryLocked()) return true;
    File file = fs_->open(recoveryPath(), FILE_O_WRITE);
    if (!file) return false;
    const uint8_t marker = 1;
    const bool written = file.write(&marker, sizeof(marker)) == sizeof(marker);
    file.close();
    return written && recoveryLocked();
  }
  bool clearExternalRecovery() {
    if (!fs_) return false;
    return !recoveryLocked() || (fs_->remove(recoveryPath()) && !recoveryLocked());
  }
  void holdExternalRadioReset() {
#ifdef P_LORA_RESET
    digitalWrite(P_LORA_RESET, LOW);
    pinMode(P_LORA_RESET, OUTPUT);
#endif
  }
  bool validExternalReading(uint16_t mv) const {
    // The CPU ADC may represent the regulated supply, not the battery.
    return !cpu_fallback_ && mv != INVALID_MV && mv <= 26000;
  }
  char external_recovery_command_[160] = {};
  size_t external_recovery_len_ = 0;
  bool external_recovery_overflow_ = false;
  void serviceExternalRecoveryCLI() {
    // No mesh, radio or general CLI commands before the radio is initialized.
    // Source changes need a full boot; beginRadio's externalBattery is by value.
    for (unsigned i = 0; i < sizeof(external_recovery_command_) && Serial.available(); ++i) {
      const char c = Serial.read();
      if (c == '\r' || c == '\n') {
        if (external_recovery_overflow_) Serial.println("ERR battery command too long");
        else if (external_recovery_len_) {
          external_recovery_command_[external_recovery_len_] = 0;
          const char* cmd = external_recovery_command_;
          char reply[160] = {};
          if (!strncmp(cmd, "battery.source", 14) || !strcmp(cmd, "battery reset")) {
            Serial.println("ERR change source/reset settings after normal startup");
          } else if (handleCommand(cmd, reply, sizeof(reply))) {
            Serial.println(reply);
          } else {
            Serial.println("ERR radio inhibited; only battery commands available");
          }
        }
        external_recovery_len_ = 0;
        external_recovery_overflow_ = false;
      } else if (external_recovery_len_ < sizeof(external_recovery_command_) - 1 && !external_recovery_overflow_) {
        external_recovery_command_[external_recovery_len_++] = c;
      } else {
        external_recovery_overflow_ = true;
      }
    }
  }
  void feedRecoveryWatchdog() {
    // Same hardware feed as RadioStartup; do not confirm an OTA trial early.
    if (NRF_WDT->RUNSTATUS) {
      for (unsigned i = 0; i < 8; ++i) {
        if (NRF_WDT->RREN & (1UL << i)) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
      }
    }
  }
  void resetIntoExternalRecovery() {
    holdExternalRadioReset();
    // Never reset into a potentially unlocked boot if the marker could not be
    // saved. Keep the radio held in reset and retry storage in place.
    while (!latchExternalRecovery()) {
      feedRecoveryWatchdog();
      Serial.println("Battery: cannot persist recovery lock; radio inhibited");
      serviceExternalRecoveryCLI();
      if (!config_.enabled) break; // explicit persisted bench override
      vTaskDelay(pdMS_TO_TICKS(1000));
    }
    NVIC_SystemReset();
  }
  void pollExternalBattery() {
    const uint16_t first = voltage();
#if defined(EBYTE_E22_900M33S)
    if (first == INVALID_MV) { warnE22MissingBattery(); return; }
#endif
    if (cpu_fallback_) {
      // Non-E22 boards retain their original CPU fallback thresholds, never
      // applying LTO thresholds to the regulated supply. Do not mix sources.
      if (first < 1000 || first > 5000 || board_.isExternalPowered()) return;
      if (first < 3500) Serial.printf("Battery: CPU fallback warning %u mV\n", first);
      if (first >= 3000) return;
      for (unsigned i = 0; i < 2; ++i) {
        delay(250);
        const uint16_t mv = voltage();
        if (!cpu_fallback_ || mv < 1000 || mv >= 3000 || board_.isExternalPowered()) return;
      }
      resetIntoExternalRecovery();
      return;
    }
    if (!validExternalReading(first)) {
      Serial.println("Battery: INA3221 unavailable/invalid; recovery required");
      resetIntoExternalRecovery();
      return;
    }
    if (first < config_.warning_mv)
      Serial.printf("Battery: warning %u mV (limit %u mV)\n", first, config_.warning_mv);
    if (first >= config_.shutdown_mv) return;
    // Three low samples, or an invalid external reading, trigger lockout.
    for (unsigned i = 0; i < 2; ++i) {
      delay(250);
      const uint16_t mv = voltage();
#if defined(EBYTE_E22_900M33S)
      if (mv == INVALID_MV) { warnE22MissingBattery(); return; }
#endif
      if (cpu_fallback_) return; // Re-evaluate against CPU limits on the next poll.
      if (!validExternalReading(mv)) { resetIntoExternalRecovery(); return; }
      if (mv >= config_.shutdown_mv) return;
    }
    Serial.printf("Battery: critical voltage (first %u mV); latching recovery\n", first);
    resetIntoExternalRecovery();
  }
  void waitForExternalRecovery(void (*feedWatchdog)()) {
    holdExternalRadioReset();
    bool locked = recoveryLocked();
    recovery_active_ = true;
    struct ActiveScope { bool& active; ~ActiveScope() { active = false; } } scope{recovery_active_};
    recovery_elapsed_ = recovery_restarts_ = recovery_clear_failures_ = 0;
    recovery_phase_ = "entry";
    Serial.printf("Battery: INA recovery entry ch=%u addr=0x%02X saved_lock=%u reset=0x%lX uptime=%lus\n",
                  config_.channel, config_.address, locked, (unsigned long)g_nrf52_reset_reason,
                  (unsigned long)(millis()/1000UL));
    bool stable = false;
    TickType_t stable_since = 0;
    unsigned report_ticks = 0;
    uint32_t saved_sequence = sequence_;
#if defined(EBYTE_E22_900M33S)
    unsigned low_samples = 0;
#endif
    for (;;) {
      if (feedWatchdog) feedWatchdog();
      serviceExternalRecoveryCLI();
      if (!config_.enabled) { recovery_phase_ = "disabled"; return; } // preserve marker
      if (saved_sequence != sequence_) {
        saved_sequence = sequence_;
        if (stable) ++recovery_restarts_;
        Serial.println("Battery: recovery timer restarted: settings changed");
        recovery_elapsed_ = 0;
        stable = false; // settings changed: qualify against the new values
#if defined(EBYTE_E22_900M33S)
        low_samples = 0;
#endif
      }
      const uint16_t mv = voltage();
      recovery_mv_ = mv;
#if defined(EBYTE_E22_900M33S)
      // Keep any existing recovery marker, but do not hold the device hostage
      // to a disconnected sensor. Requalify if the monitor returns.
      if (mv == INVALID_MV) { recovery_phase_ = "ina-missing"; warnE22MissingBattery(); return; }
      // A normal software reset leaves the boosted supply powered. Do not
      // create a new discharge lock just because the cell is in the gap
      // between shutdown and recovery. Never bypass a saved lock, unknown
      // reset reason, or the cold-start voltage check.
      if (!locked && fs_ && g_nrf52_reset_reason == POWER_RESETREAS_SREQ_Msk) {
        if (mv >= config_.shutdown_mv) {
          recovery_phase_ = "soft-reboot";
          Serial.printf("Battery: software reset at %u mV; no recovery lock\n", mv);
          return;
        }
        // Match the runtime cutoff: three low samples, 250 ms apart.
        if (++low_samples < 3) {
          vTaskDelay(pdMS_TO_TICKS(250));
          continue;
        }
      }
#endif
      if (cpu_fallback_) {
        // Missing INA alone must not lock out RAK/XIAO and other boards.
        // Preserve an existing marker for when the external sensor returns.
        if (stable) ++recovery_restarts_;
        recovery_elapsed_ = 0;
        recovery_phase_ = "cpu-fallback";
        stable = false;
        if (mv > 3300 && mv <= 5000) return;
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }
      const bool healthy = validExternalReading(mv) && mv >= config_.recovery_mv;
      if (!locked && fs_ && healthy) {
        recovery_phase_ = "healthy-boot";
        Serial.printf("Battery: healthy boot at %u mV; no recovery lock\n", mv);
        return;
      }
      if (!locked) {
        locked = true;
        Serial.printf("Battery: recovery required; %u mV for %lu s\n",
                      config_.recovery_mv, (unsigned long)config_.delay_seconds);
      }
      const bool persisted = latchExternalRecovery();
      // If storage is unavailable do not permit an untracked recovery.
      const TickType_t now = xTaskGetTickCount();
      const TickType_t hold_ticks = config_.delay_seconds * pdMS_TO_TICKS(1000UL);
      if (!healthy || !persisted) {
        if (stable) {
          ++recovery_restarts_;
          Serial.printf("Battery: recovery timer restarted: mv=%u require=%u stored=%u\n",
                        mv, config_.recovery_mv, persisted);
        }
        recovery_phase_ = persisted ? "below-recover" : "lock-save-failed";
        recovery_elapsed_ = 0;
        stable = false;
      } else {
        if (!stable) { stable_since = now; stable = true; }
        recovery_elapsed_ = (TickType_t)(now - stable_since) / pdMS_TO_TICKS(1000UL);
        recovery_phase_ = "holding";
        if ((TickType_t)(now - stable_since) >= hold_ticks) {
          if (clearExternalRecovery()) {
            recovery_phase_ = "recovered";
            Serial.printf("Battery: recovered at %u mV; lock cleared\n", mv);
            return;
          }
          recovery_phase_ = "lock-clear-failed";
          if (recovery_clear_failures_++ == 0)
            Serial.println("Battery: recovery voltage/time satisfied but lock removal failed");
        }
      }
      if ((report_ticks++ % 5) == 0) {
        const unsigned long elapsed_s = stable ? (unsigned long)((TickType_t)(now - stable_since) / pdMS_TO_TICKS(1000UL)) : 0;
        const unsigned long remaining_s = elapsed_s >= config_.delay_seconds ? 0 : config_.delay_seconds - elapsed_s;
        if (!persisted) Serial.println("Battery: recovery lock storage unavailable; radio inhibited");
        else if (!validExternalReading(mv)) Serial.println("Battery: INA3221 unavailable/invalid; radio inhibited");
        else Serial.printf("Battery: recovery locked, %u mV, require %u mV, %lu s remaining\n",
                           mv, config_.recovery_mv, remaining_s);
      }
      vTaskDelay(pdMS_TO_TICKS(1000));
    }
  }
#if defined(EBYTE_E22_900M33S)
  void warnE22MissingBattery() {
    Serial.printf("Battery: WARNING INA3221 CH2 at 0x%02X unavailable/invalid; continuing without battery protection\n",
                  (unsigned)kE22BatteryAddress);
  }
#endif
  static bool valid(const Settings& s) {
#if defined(EBYTE_E22_900M33S)
    // Reject saved CPU/other-channel settings; allow explicit bench disable.
    if (s.channel != 2 || s.address != kE22BatteryAddress ||
        s.shutdown_mv < 2500 || s.shutdown_mv > 3500 ||
        s.warning_mv > 4200 || s.recovery_mv < 3300 || s.recovery_mv > 4200) return false;
#endif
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
      // V1 explicitly used the CPU ADC; do not reinterpret it as INA CH2.
      rec.cfg.channel = 0;
      rec.cfg.address = 0x40;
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
