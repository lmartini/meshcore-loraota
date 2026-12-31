// Exercise the unmodified LoRaOTA sender through its public transport interface.
#include "Protocol.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace lora_sender;

struct Fixture : ImageReader, Transport {
  Sender sender;
  Session session{912000000, {1}};
  uint32_t ms = 0;
  uint8_t packet[FRAME_MAX]{};
  size_t length = 0;
  std::vector<int> changes;

  uint32_t size() const override { return 100000; }
  bool read(uint32_t, uint8_t* bytes, size_t n) override {
    memset(bytes, 0x5a, n);
    return true;
  }
  uint32_t now() const override { return ms; }
  bool adaptive() const override { return true; }
  bool configureFSK() override { return true; }
  bool configure(uint8_t, uint8_t, uint8_t) override { return true; }
  int receive(uint8_t* p, size_t n) override {
    assert(length <= n);
    memcpy(p, packet, length);
    int result = int(length);
    length = 0;
    return result;
  }
  bool send(const uint8_t* p, size_t n) override {
    assert(!length && n <= FRAME_MAX);
    memcpy(packet, p, n);
    return true;
  }
  void reply(uint8_t type, uint32_t value, uint8_t status) {
    length = makeFrame(type, 42, value, &status, 1, session.key, packet);
    sender.tick(*this);
    assert(sender.active());
  }
  void begin(unsigned offset = 0) {
    sender.allowFSK(true);
    assert(sender.begin(*this, {4631, size(), {}}, session, 42));
    sender.tick(*this);
    assert(packet[3] == BEGIN);
    reply(ACK, offset, READY);
  }
  void data(bool ok) {
    sender.tick(*this);
    assert(packet[3] == DATA);
    if (ok) reply(ACK, sender.offset() + CHUNK, WRITTEN);
    else { ms += 1000; sender.tick(*this); }
  }
  void change(bool failProbe = false, bool failConfig = false) {
    sender.tick(*this);
    assert(packet[3] == CONFIG || packet[3] == CONFIG_FSK);
    int level = packet[3] == CONFIG_FSK ? 4 : packet[13] == 6 ? 3 : 7 - packet[12];
    changes.push_back(level);
    if (failConfig) { ms += 2000; sender.tick(*this); return; }
    reply(CONFIG_ACK, packet[8], READY);
    ms += 500;
    sender.tick(*this);
    assert(int(sender.speedLevel()) == level);
    for (int i = 0; i < 3 && level == 4; ++i) {
      assert(sender.probingFSK());
      sender.tick(*this);
      assert(packet[3] == STATUS);
      if (i == 2 && failProbe) { ms += 1000; sender.tick(*this); return; }
      reply(ACK, sender.offset(), WRITTEN);
    }
    assert(!sender.probingFSK());
  }
  void recover() {
    assert(sender.recovering());
    ms += 11999;
    sender.tick(*this);
    assert(sender.recovering());
    ++ms;
    sender.tick(*this);
    assert(!sender.recovering() && sender.speedLevel() == 0);
    changes.push_back(0);
  }
  void clean(int count) { while (count--) data(true); }
  void trace() {
    for (int n : changes) printf("%d", n);
    puts("");
  }
};

int main() {
  Fixture f;
  f.begin();
  f.data(true);
  f.change();
  for (int i = 0; i < 4; ++i) { f.data(false); f.clean(2); }
  f.data(false);
  f.change();
  f.clean(19);
  f.data(false);
  f.clean(21);
  f.change();
  f.clean(50);
  f.change(true);
  f.recover();
  f.change();
  f.clean(50);
  f.change();
  f.trace();

  Fixture g;
  g.begin(CHUNK);
  g.change(false, true);
  g.recover();
  g.change();
  g.trace();

  Fixture h;
  h.begin();
  for (int i = 0; i < 10; ++i) h.data(false);
  h.recover();
  h.data(true);
  h.trace();
}
