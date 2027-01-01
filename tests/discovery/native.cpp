#include <cassert>
#include <cstdio>
#include <helpers/AdvertObservations.h>
#include <helpers/ui/RepeaterDiscovery.h>

ColorVal UIColor::primary_txt;

// Heltec's classic font wraps if the next cursor position exceeds x=295.
struct DiscoveryDisplay : DisplayDriver {
  int x = 0, y = 0, labelEnd = 0, metrics = 0;
  DiscoveryDisplay() : DisplayDriver(296, 128) {}
  bool isOn() override { return true; }
  void turnOn() override {}
  void turnOff() override {}
  void clear() override {}
  void startFrame(ColorVal) override {}
  void endFrame() override {}
  void setTextSize(int) override {}
  void setColor(ColorVal) override {}
  void fillRect(int, int, int, int) override {}
  void drawRect(int, int, int, int) override {}
  void drawXbm(int, int, const uint8_t*, int, int) override {}
  void setCursor(int col, int row) override { x = col; y = row; }
  uint16_t getTextWidth(const char* s) override { return 6 * strlen(s); }
  void print(const char* s) override {
    const int end = x + getTextWidth(s);
    assert(x >= 0 && end <= width() - 1);
    if (x == 0) labelEnd = end;
    if (strstr(s, " dBm ")) {
      assert(labelEnd > 0 && labelEnd + 3 <= x);
      assert(y == 20 + 11 * metrics);
      ++metrics;
    }
  }
};

struct RadioStub {
  struct Contact { const char* name; } contact{"Long repeater name at 11000 ft"};
  Contact* lookupContactByPubKey(const uint8_t*, size_t) { return &contact; }
  mesh::Packet request;
  bool fail = false;
  RadioStub* getRNG() { return this; }
  void random(uint8_t* out, size_t n) { memset(out, 0, n); }
  mesh::Packet* createControlData(const uint8_t* data, size_t n) {
    if (fail) return nullptr;
    memcpy(request.payload, data, n);
    request.payload_len = n;
    return &request;
  }
  void sendZeroHop(mesh::Packet* pkt) {
    assert(pkt->payload_len == 6 && pkt->payload[0] == 0x80 && pkt->payload[1] == 4);
  }
};

int main() {
  for (unsigned width = 1; width <= 3; ++width) {
    mesh::AdvertObservations obs;
    mesh::Packet via;
    via.header = (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT) | ROUTE_TYPE_FLOOD;
    via.payload_len = 1;
    via.payload[0] = 42; // synthetic fingerprint only
    via.setPathHashSizeAndCount(width, 1);
    mesh::Packet zero = via;
    zero.setPathHashCount(0);
    mesh::Packet local = zero;
    local.header = (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT) | ROUTE_TYPE_DIRECT;
    local.path_len = 0;
    mesh::Packet share = local;
    share.header = (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT) | ROUTE_TYPE_TRANSPORT_DIRECT;
    share.transport_codes[0] = share.transport_codes[1] = 0;
    assert(!obs.wantDuplicate(zero, 100));
    obs.record(via, 100);
    assert(!obs.wantDuplicate(via, 101) && !obs.wantDuplicate(share, 101));
    assert(obs.wantDuplicate(zero, 101) && obs.wantDuplicate(local, 101));
    assert(!obs.wantDuplicate(local, 160));
    assert(obs.record(local, 102) == 100);
    assert(!obs.wantDuplicate(zero, 103));
    mesh::AdvertObservations reverse;
    assert(reverse.record(zero, 200) == 0);
    assert(reverse.wantDuplicate(via, 201));
    assert(reverse.record(via, 201) == 201 && !reverse.wantDuplicate(via, 202));
  }

  RadioStub radio;
  RepeaterDiscovery<3> scan;
  mesh::Packet p;
  p.header = (PAYLOAD_TYPE_CONTROL << PH_TYPE_SHIFT) | ROUTE_TYPE_DIRECT;
  p.payload_len = 6 + PUB_KEY_SIZE;
  memset(p.payload, 0, p.payload_len);
  p.payload[0] = 0x92;
  p._snr = 17;
  uint8_t self[PUB_KEY_SIZE] = {1};
  uint32_t start = UINT32_MAX - 900;
  auto accept = [&](uint32_t ms) { return scan.receive(p, self, -108, start + ms); };
  p.payload[6] = 2;
  assert(!accept(0));
  assert(scan.start(radio, start));
  assert(!accept(1)); // mismatched tag
  memcpy(p.payload + 2, radio.request.payload + 2, 4);
  p.path_len = 1;
  assert(!accept(2));
  p.path_len = 0;
  p.payload[0] = 0x94;
  assert(!accept(3));
  p.payload[0] = 0x92;
  p.payload_len = 14;
  assert(!accept(4)); // no unconfirmed prefix matches
  p.payload_len = 6 + PUB_KEY_SIZE;
  p.payload[6] = 1;
  assert(!accept(5));
  p.payload[6] = 0;
  assert(!accept(6));
  p.payload[6] = 2;
  assert(accept(7) && !accept(8));
  p.payload[37] = 1;
  p.payload[1] = uint8_t(-128);
  p._snr = -127;
  assert(accept(1000)); // same prefix, different full key
  for (int names = 0; names <= 1; ++names) {
    DiscoveryDisplay screen;
    scan.render(screen, radio, names, "Discover", start + 1001);
    assert(screen.metrics == 2);
  }
  p.payload[37] = 2;
  assert(!accept(15000));
  assert(scan.start(radio, start + 16000));
  assert(!accept(16001)); // old scan
  memcpy(p.payload + 2, radio.request.payload + 2, 4);
  scan.clear();
  assert(!accept(16002));
  radio.fail = true;
  assert(!scan.start(radio, start + 23000) && !accept(23001));
  puts("Advert ordering and repeater discovery passed");
}
