#pragma once

#include <RTClib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Fixed, unconditional five-second grace period for the CLI reply. Keep the
// mesh loop running; failed allocation, TX failure or absent RCLI ACK must not
// cancel or extend the reboot. UTC is for display; timing uses millis only.
class CLIReboot {
  bool pending_ = false;
  bool reset_clock_ = false;
  uint32_t started_ = 0, requested_at_ = 0;

  void formatReply(char* reply, bool already) const {
    DateTime dt(requested_at_);
    // Under 96 bytes, including optional three-character companion CLI prefix.
    snprintf(reply, 93, already
                 ? "OK %s pending; requested=%04u-%02u-%02uT%02u:%02u:%02uZ; deadline unchanged"
                 : "OK %s in 5s; requested=%04u-%02u-%02uT%02u:%02u:%02uZ",
             reset_clock_ ? "clkreboot" : "reboot", unsigned(dt.year()), unsigned(dt.month()),
             unsigned(dt.day()), unsigned(dt.hour()), unsigned(dt.minute()), unsigned(dt.second()));
  }

 public:
  bool handle(const char* command, char* reply, bool admin, uint32_t now, uint32_t epoch) {
    bool reset = strncmp(command, "clkreboot", 9) == 0;
    if (!reset && strncmp(command, "reboot", 6) != 0) return false;
    const char* end = command + (reset ? 9 : 6);
    while (*end == ' ' || *end == '\t') ++end;
    if (*end) { strcpy(reply, "ERR use reboot or clkreboot (no arguments)"); return true; }
    if (!admin) { strcpy(reply, "ERR admin only"); return true; }
    if (pending_) {
      formatReply(reply, true);
      return true;
    }
    pending_ = true;
    reset_clock_ = reset;
    started_ = now;
    requested_at_ = epoch;
    formatReply(reply, false);
    return true;
  }

  bool due(uint32_t now) const {
    return pending_ && uint32_t(now - started_) >= 5000u;
  }
  bool resetsClock() const { return reset_clock_; }
#ifdef HSM_REPEATER
  bool pending() const { return pending_; }
#endif
};
