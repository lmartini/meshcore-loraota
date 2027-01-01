// SPDX-License-Identifier: MIT
#pragma once
#include <helpers/ui/DisplayDriver.h>
#include <stdint.h>

// One screen of unfiltered CLI replies, in RAM only. The classic font uses
// 6x8 cells. Starting at x=4 leaves the final cursor at 292 (limit 295).
class E290Console {
  static constexpr unsigned Rows = 11, Columns = 48;
  char lines[Rows][Columns + 1] = {};
  unsigned first = 0, count = 0, column = 0;
  bool dirty = false, afterCR = false, utf8 = false;

  void newLine() {
    if (count == Rows) first = (first + 1) % Rows;
    else ++count;
    column = 0;
    current()[0] = 0;
    dirty = true;
  }
  char* current() { return lines[(first + count - 1) % Rows]; }

 public:
  // Use the same line discipline for streamed CLI dumps and normal replies.
  void write(uint8_t c) {
    if (utf8 && (c & 0xc0) == 0x80) return;
    utf8 = c >= 0xc0;
    if (c == '\n' && afterCR) { afterCR = false; return; }
    afterCR = c == '\r';
    if (afterCR || c == '\n') {
      if (!column) newLine();
      column = 0;
      return;
    }
    if (c == '\t') c = ' ';
    if (c < 32 || c == 127) return;
    if (!column || column == Columns) newLine();
    char* line = current();
    line[column++] = c < 128 ? char(c) : char(0xdb);
    line[column] = 0;
    dirty = true;
  }

  void append(const char* text) {
    if (!*text) return;
    if (column) write('\n');
    while (*text) write(*text++);
    if (column) write('\n');
    afterCR = utf8 = false;
  }

  // Command handlers have many early returns. Capture the result on exit,
  // after the transport prefix, without echoing input or changing the reply.
  class Capture {
    E290Console& console;
    const char* reply;
   public:
    Capture(E290Console& out, char* result) : console(out), reply(result) { result[0] = 0; }
    ~Capture() { console.append(reply); }
  };

  bool pending() const { return dirty; }
  bool empty() const { return !count; }
  void draw(DisplayDriver& display, const char* name) {
    char title[32];
    display.translateUTF8ToBlocks(title, name, sizeof(title));
    display.setTextSize(1);
    display.setColor(UIColor::primary_txt);
    display.fillRect(0, 0, display.width(), 14);
    display.setColor(UIColor::window_bkg);
    display.drawTextCentered(display.width()/2, 3, *title ? title : "E290 Repeater");
    display.setColor(UIColor::primary_txt);
    for (unsigned i = 0; i < count; ++i) {
      display.setCursor(4, 18 + i * 10);
      display.print(lines[(first + i) % Rows]);
    }
    dirty = false;
  }
};
