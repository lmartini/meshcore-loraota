// Run from the repository root with sh tests/e290_console/run.sh
#include <helpers/ui/server/E290Console.h>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

ColorVal UIColor::primary_txt = 0, UIColor::window_bkg = 1;

struct Panel : DisplayDriver {
  bool on = false;
  int x = 0, y = 0;
  ColorVal color = 0;
  std::string title;
  std::vector<std::string> rows;
  Panel() : DisplayDriver(296, 128) {}
  bool isOn() override { return on; }
  void turnOn() override { on = true; }
  void turnOff() override { on = false; }
  void clear() override { rows.clear(); title.clear(); }
  void startFrame(ColorVal) override { clear(); }
  void endFrame() override {}
  void setTextSize(int size) override { assert(size == 1); }
  void setColor(ColorVal c) override { color = c; }
  void setCursor(int col, int row) override { x = col; y = row; }
  void fillRect(int, int, int, int) override {}
  void drawRect(int, int, int, int) override {}
  void drawXbm(int, int, const uint8_t*, int, int) override {}
  uint16_t getTextWidth(const char* s) override { return 6 * strlen(s); }
  void print(const char* s) override {
    assert(x >= 0 && x + getTextWidth(s) <= width() - 1);
    assert(y >= 0 && y + 8 <= height());
    if (y == 3) {
      assert(color == UIColor::window_bkg && x * 2 + getTextWidth(s) == width());
      title = s;
    } else {
      assert(color == UIColor::primary_txt && y == 18 + int(rows.size()) * 10);
      rows.emplace_back(s);
    }
  }
};

static void dispatch(E290Console& console, char* reply, const char* text) {
  E290Console::Capture capture(console, reply);
  if (!text) return;
  strcpy(reply, text);
}

int main() {
  Panel panel;
  E290Console console;
  char result[164] = "01|";
  dispatch(console, result + 3, nullptr);
  assert(!console.pending() && console.empty());
  const char* ota = "OK loraota 915.500000 120s; starts in 10s; key=0123456789abcdef0123456789abcdef";
  dispatch(console, result + 3, ota);
  assert(std::string(result) == std::string("01|") + ota);
  console.append("password now: example");
  std::string key(128, 'A');
  console.append(key.c_str());
  assert(console.pending());
  console.draw(panel, "Mountain");
  assert(!console.pending() && panel.title == "Mountain" && panel.rows.size() == 6);
  assert(panel.rows[0] + panel.rows[1] == ota);
  assert(panel.rows[2] == "password now: example");
  assert(panel.rows[3] + panel.rows[4] + panel.rows[5] == key);

  panel.clear();
  console.append((std::string(48, 'x') + "\r\nsecond\n\nthird\r").c_str());
  for (char c : std::string("stream\r\n")) console.write(c);
  console.draw(panel, "A repeater with a 31 byte name!");
  assert(panel.title == "A repeater with a 31 byte name!");
  assert(panel.rows.size() == 11 && panel.rows[6].size() == 48);
  assert(panel.rows[7] == "second" && panel.rows[8].empty());
  assert(panel.rows[9] == "third" && panel.rows[10] == "stream");

  for (int i = 0; i < 1000; ++i) console.append(std::to_string(i).c_str());
  panel.clear();
  console.draw(panel, "Renamed");
  assert(panel.title == "Renamed" && panel.rows.size() == 11);
  for (int i = 0; i < 11; ++i) assert(panel.rows[i] == std::to_string(989 + i));
  puts("E290 CLI layout, unfiltered replies, wrapping and scrollback passed");
  return 0;
}
