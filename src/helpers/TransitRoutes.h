#pragma once

#include <Dispatcher.h>
#include <helpers/RouteCache.h>

namespace mesh {

// Repeater only. The outbound queue owns the first copy until TX starts.
// Never retain a pointer to a packet or extend its scheduled send time.
class TransitRoutes {
 public:
  uint32_t matches = 0, swaps = 0;

  // Called for a released flood. Only a copy of an already admitted
  // retransmission can match. Recheck policy without spending quota again.
  template<class Eligible>
  void consider(PacketManager& queue, const Packet& rx, const uint8_t* self, Eligible eligible) {
    const int total = queue.getOutboundTotal();
    if (!total || !rx.isRouteFlood() || !Packet::isValidPathLen(rx.path_len)) return;
    const unsigned width = rx.getPathHashSize();
    const unsigned hops = rx.getPathHashCount();
    const unsigned bytes = hops * width;
    if (hops >= 63 || bytes + width > MAX_PATH_SIZE ||
        rx.getRawLength() + width > MAX_TRANS_UNIT) return;

    for (int i=0; i<total; ++i) {
      Packet* tx = queue.getOutboundByIdx(i);
      if (!tx || tx->header != rx.header || tx->payload_len != rx.payload_len ||
          tx->getPathHashSize() != width || !Packet::isValidPathLen(tx->path_len)) continue;
      // Locally originated floods have no hops. Forwarded copies have
      // already had this repeater's ID appended by Mesh::routeRecvPacket.
      unsigned n = tx->getPathHashCount();
      if (!n || memcmp(tx->path + (n-1)*width, self, width)) continue;
      if (rx.hasTransportCodes() &&
          memcmp(tx->transport_codes, rx.transport_codes, sizeof(rx.transport_codes))) continue;
      if (memcmp(tx->payload, rx.payload, rx.payload_len)) continue;
      if (!eligible()) return;
      // A later copy may have looped back. Be conservative even if the
      // repeater allows repeated IDs for normal first-copy forwarding.
      for (unsigned j=0; j<bytes; j+=width) {
        if (!memcmp(rx.path+j, self, width)) return;
      }
      ++matches;
      if (!RouteCache::better(rx, n-1, tx->_snr)) return;
      // Copy the actual traversed path as a unit. Keep the original queue
      // slot, priority, payload, transport codes and due time.
      memcpy(tx->path, rx.path, bytes);
      memcpy(tx->path+bytes, self, width);
      tx->setPathHashSizeAndCount(width, hops+1);
      tx->_snr = rx._snr;
      ++swaps;
      return;
    }
  }

  bool command(const char* args, char* out, bool admin, bool enabled) const {
    if (!args || strcmp(args, "transit")) return false;
    if (!admin) strcpy(out, "ERR admin only");
    else snprintf(out,128,"transit %s match=%lu swap=%lu",enabled ? "on" : "off",
                  (unsigned long)matches,(unsigned long)swaps);
    return true;
  }
};

}
