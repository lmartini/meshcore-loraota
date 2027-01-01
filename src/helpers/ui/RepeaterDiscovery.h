#pragma once

#include <helpers/AdvertDataHelpers.h>
#include <helpers/ui/DisplayDriver.h>
#include <stdio.h>
#include <string.h>

// On-radio discovery only. The serial/BLE control API remains unrestricted.
template<size_t Capacity>
class RepeaterDiscovery {
  struct Reply {
    uint8_t key[PUB_KEY_SIZE];
    uint32_t elapsed;
    int16_t rssi;
    int8_t out_q4, in_q4;
  };
  Reply rows[Capacity];
  size_t count = 0;
  uint32_t tag = 0, started = 0;
  bool opened = false, sent = false;
  // Milliseconds from queuing the request. Leave time for randomized replies.
  static constexpr uint32_t WINDOW = 15000;
  static constexpr uint32_t RETAIN = 60000;
  static constexpr uint32_t RETRY = 5000;

  static int db(int q4) { return (q4 + (q4 < 0 ? -2 : 2)) / 4; }

 public:
  void clear() {
    count = 0;
    opened = false;
  }

  void poll(uint32_t now) {
    if (opened && now - started >= RETAIN) clear();
    if (sent && now - started >= RETRY) sent = false;
  }

  template<class Node>
  bool start(Node& node, uint32_t now) {
    poll(now);
    if (sent) return false;
    clear();
    uint32_t next;
    node.getRNG()->random((uint8_t*)&next, sizeof(next));
    if (!next || next == tag) next = tag == UINT32_MAX ? 1 : tag + 1;
    // v1.19 DISCOVER_REQ, prefix_only=0, repeater bit only.
    uint8_t data[6] = {0x80, 1 << ADV_TYPE_REPEATER};
    memcpy(data + 2, &next, sizeof(next));
    auto pkt = node.createControlData(data, sizeof(data));
    if (!pkt) return false;
    tag = next;
    started = now;
    opened = sent = true;
    node.sendZeroHop(pkt);
    return true;
  }

  bool receive(const mesh::Packet& p, const uint8_t* self, int rssi, uint32_t now) {
    poll(now);
    if (!opened || now - started >= WINDOW || count >= Capacity ||
        !p.isRouteDirect() || p.getPathHashCount() != 0 ||
        p.getPayloadType() != PAYLOAD_TYPE_CONTROL || p.payload_len != 6 + PUB_KEY_SIZE ||
        p.payload[0] != (0x90 | ADV_TYPE_REPEATER) ||
        memcmp(p.payload + 2, &tag, sizeof(tag))) return false;

    const uint8_t* key = p.payload + 6;
    static const uint8_t empty[PUB_KEY_SIZE] = {};
    if (!memcmp(key, self, PUB_KEY_SIZE) || !memcmp(key, empty, PUB_KEY_SIZE)) return false;
    for (size_t i = 0; i < count; ++i)
      if (!memcmp(rows[i].key, key, PUB_KEY_SIZE)) return false;

    Reply& r = rows[count++];
    memcpy(r.key, key, PUB_KEY_SIZE);
    r.elapsed = now - started;
    r.rssi = rssi;
    r.out_q4 = (int8_t)p.payload[1];  // remote SNR of the request
    r.in_q4 = p._snr;                 // local SNR of this response
#if MESH_DEBUG
    char hex[PUB_KEY_SIZE * 2 + 1];
    mesh::Utils::toHex(hex, key, PUB_KEY_SIZE);
    MESH_DEBUG_PRINTLN("Discovery tag=%08lx dt=%lums key=%s RSSI=%d SNR(out,in)x4=%d,%d",
        (unsigned long)tag, (unsigned long)r.elapsed, hex, r.rssi, r.out_q4, r.in_q4);
#endif
    return true;
  }

  template<class Node>
  int render(DisplayDriver& display, Node& node, bool names, const char* hint, uint32_t now) {
    poll(now);
    display.setColor(UIColor::primary_txt);
    const bool wide = display.width() >= 220;
    int y = 20;
    for (size_t i = 0; i < count && y + 10 <= display.height(); ++i, y += 11) {
      const Reply& r = rows[i];
      char key[9], label[44], metrics[40];
      mesh::Utils::toHex(key, r.key, 4);
      auto contact = names ? node.lookupContactByPubKey(r.key, PUB_KEY_SIZE) : nullptr;
      if (wide) {
        snprintf(metrics, sizeof(metrics), "%d dBm  %.1f>%.1f", r.rssi, r.out_q4 / 4.0, r.in_q4 / 4.0);
      } else {
        snprintf(metrics, sizeof(metrics), "%d %d>%d", r.rssi, db(r.out_q4), db(r.in_q4));
      }
      // Heltec checks the next cursor position against the inclusive right
      // edge (295 on E290). Leave the same inset as the OTA receiver list.
      const int right = display.width() - (wide ? 2 : 0);
      const int x = right - display.getTextWidth(metrics);
      if (contact && contact->name[0]) {
        char name[32];
        display.translateUTF8ToBlocks(name, contact->name, sizeof(name));
        snprintf(label, sizeof(label), "%.*s %s", wide ? 8 : 4, key, name);
      } else {
        snprintf(label, sizeof(label), "%s", key);
        // Keep a complete byte prefix on narrow displays.
        if ((int)display.getTextWidth(label) > x - 3) label[4] = 0;
      }
      if (x > 3) display.drawTextEllipsized(0, y, x - 3, label);
      display.setCursor(x > 0 ? x : 0, y);
      display.print(metrics);
    }
    const bool active = opened && now - started < WINDOW;
    if (y + 10 <= display.height()) {
      const char* status = active ? "Scanning..." : (opened && !count ? "No replies" : hint);
      if (display.getTextWidth(status) > display.width()) status = "Discover";
      display.drawTextCentered(display.width()/2, display.height()-11, status);
    }
    return active ? 1000 : 5000;
  }
};
