#pragma once
#include <stdint.h>
#include <time.h>
// Host substitute for the RTClib DateTime accessor API; libc supplies UTC dates.
class DateTime {
  struct tm tm_;
 public:
  explicit DateTime(uint32_t epoch) {
    time_t value = epoch;
    tm_ = *gmtime(&value);
  }
  unsigned year() const { return tm_.tm_year + 1900; }
  unsigned month() const { return tm_.tm_mon + 1; }
  unsigned day() const { return tm_.tm_mday; }
  unsigned hour() const { return tm_.tm_hour; }
  unsigned minute() const { return tm_.tm_min; }
  unsigned second() const { return tm_.tm_sec; }
};
