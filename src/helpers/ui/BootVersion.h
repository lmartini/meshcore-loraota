#pragma once
#include <helpers/ui/DisplayDriver.h>
#include <stdio.h>
#include <string.h>

// Prefer the full device string. On narrow displays drop the upstream prefix
// before sacrificing the local release. Leave a margin for Heltec's wrap check.
namespace boot_version {
inline bool fits(DisplayDriver& d, const char* text) {
  // Some GFX drivers measure a *wrapped* string as one screen wide.
  // Check the unwrapped advances as well, especially on 128-pixel OLEDs.
  if (d.getTextWidth(text) + 2 > d.width()) return false;
  int width = 0;
  for (const char* p = text; *p; ++p) {
    char glyph[] = {*p, 0};
    width += d.getTextWidth(glyph);
    if (width + 2 > d.width()) return false;
  }
  return true;
}
inline void draw(DisplayDriver& d, int y, const char* version, const char* date = nullptr) {
  d.setTextSize(1);
  char line[64];
  if (date && *date) {
    const int n = snprintf(line, sizeof(line), "%s (%s)", version, date);
    if (n > 0 && n < int(sizeof(line)) && fits(d, line)) {
      d.drawTextCentered(d.width()/2, y, line);
      return;
    }
  }
  const char* label = version;
  const char* suffix = strchr(version, '-');
  if (suffix && !fits(d, label)) {
    label = suffix + 1;
    const char* last = strrchr(label, '-');
    if (last && last[1] == 'v' && !fits(d, label)) label = last + 1;
  }
  if (fits(d, label)) d.drawTextCentered(d.width()/2, y, label);
  else d.drawTextEllipsized(1, y, d.width()-2, label);
}
} // namespace boot_version
