#include <helpers/ui/BootVersion.h>
#include <helpers/FirmwareVersions.h>
#include <cassert>
#include <string>

struct Display : DisplayDriver {
  int x = 0, y = 0, cell;
  std::string value;
  Display(int w, int px) : DisplayDriver(w, 64), cell(px) {}
  bool isOn() override { return true; }
  void turnOn() override {}
  void turnOff() override {}
  void clear() override {}
  void startFrame(ColorVal) override {}
  void endFrame() override {}
  void setTextSize(int size) override { assert(size == 1); }
  void setColor(ColorVal) override {}
  void setCursor(int col, int row) override { x = col; y = row; }
  void fillRect(int, int, int, int) override {}
  void drawRect(int, int, int, int) override {}
  void drawXbm(int, int, const uint8_t*, int, int) override {}
  uint16_t getTextWidth(const char* s) override {
    int len = strlen(s);
    return cell * (len > width()/cell ? width()/cell : len);
  }
  void print(const char* text) override {
    assert(x >= 0 && x + int(strlen(text))*cell < width());
    assert(y >= 0 && y + 8 <= height());
    value = text;
  }
};

int main() {
  for (const char* ver : {MC_HSM_REPEATER_VERSION, MC_HSM_COMPANION_VERSION,
                           MC_LORAOTA_VERSION, MC_RAK_SENSOR_VERSION,
                           "v1.19.0-LoraOTA-v" MC_LEGACY_COMPANION_RELEASE}) {
    for (int width : {64, 72, 96, 128, 160, 200, 250, 296, 320}) {
      for (int cell : {5, 6, 8}) {
        Display display(width, cell);
        boot_version::draw(display, 18, ver, "Jan  1 2027");
        assert(display.value.find(strrchr(ver, '-')+1) != std::string::npos);
        if (width == 296) assert(display.value.find(ver) == 0);
        boot_version::draw(display, 35, ver);
        assert(display.value.find(strrchr(ver, '-')+1) != std::string::npos);
      }
    }
  }
  puts("Boot version layout passed");
}
