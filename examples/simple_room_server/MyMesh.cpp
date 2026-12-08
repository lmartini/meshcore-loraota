#include "MyMesh.h"
#include <helpers/UTF8Helpers.h>
#include <algorithm>

#define REPLY_DELAY_MILLIS 1500
#define PUSH_NOTIFY_DELAY_MILLIS 2000
#define SYNC_PUSH_INTERVAL 1200

#define PUSH_ACK_TIMEOUT_FLOOD 12000
#define PUSH_TIMEOUT_BASE 4000
#define PUSH_ACK_TIMEOUT_FACTOR 2000

#define POST_SYNC_DELAY_SECS 6

#define FIRMWARE_VER_LEVEL 1

#define REQ_TYPE_GET_STATUS 0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE 0x02
#define REQ_TYPE_GET_TELEMETRY_DATA 0x03
#define REQ_TYPE_GET_ACCESS_LIST 0x05

#define RESP_SERVER_LOGIN_OK 0 // response to ANON_REQ

#define LAZY_CONTACTS_WRITE_DELAY 5000
#ifdef DEBUG
static void printRoomPath(const char *label, const uint8_t *path, uint8_t encodedLength) {
  Serial.printf("%s encoded=0x%02X", label, (unsigned)encodedLength);

  if (encodedLength == OUT_PATH_UNKNOWN) {
    Serial.println(" UNKNOWN");
    return;
  }

  if (!mesh::Packet::isValidPathLen(encodedLength)) {
    Serial.println(" INVALID");
    return;
  }

  const unsigned hops = encodedLength & 0x3F;
  const unsigned hashBytes = (encodedLength >> 6) + 1;

  Serial.printf(" hops=%u hash_bytes=%u path=", hops, hashBytes);

  if (hops == 0) {
    Serial.print("(zero-hop)");
  }

  for (unsigned hop = 0; hop < hops; ++hop) {
    if (hop)
      Serial.print(" -> ");

    for (unsigned byte = 0; byte < hashBytes; ++byte) {
      Serial.printf("%02X", (unsigned)path[hop * hashBytes + byte]);
    }
  }

  Serial.println();
}
#endif

struct ServerStats {
  uint16_t batt_milli_volts;
  uint16_t curr_tx_queue_len;
  int16_t noise_floor;
  int16_t last_rssi;
  uint32_t n_packets_recv;
  uint32_t n_packets_sent;
  uint32_t total_air_time_secs;
  uint32_t total_up_time_secs;
  uint32_t n_sent_flood, n_sent_direct;
  uint32_t n_recv_flood, n_recv_direct;
  uint16_t err_events; // was 'n_full_events'
  int16_t last_snr;    // x 4
  uint16_t n_direct_dups, n_flood_dups;
  uint16_t n_posted, n_post_push;
};

void MyMesh::addPost(ClientInfo *client, const char *postData) { storePost(client->id, postData); }

void MyMesh::addSystemPost(const char *postData) {
  if (!postData || postData[0] == 0)
    return;

  MESH_DEBUG_PRINTLN("room.post: addSystemPost: %s", postData);

  storePost(self_id, postData);
}

void MyMesh::storePost(const mesh::Identity &author, const char *postData) {
  int idx = next_post_idx;
  // TODO: suggested postData format: <title>/<descrption>
  posts[idx].author = author; // add to cyclic queue
  StrHelper::strncpy(posts[idx].text, postData, MAX_POST_TEXT_LEN);

  posts[idx].post_timestamp = getRTCClock()->getCurrentTimeUnique();
  MESH_DEBUG_PRINTLN("room.post: storePost idx=%d text=%s", idx, posts[idx].text);
  MESH_DEBUG_PRINTLN("room.post: timestamp=%u", posts[idx].post_timestamp);
  next_post_idx = (next_post_idx + 1) % MAX_UNSYNCED_POSTS;

  next_push = futureMillis(PUSH_NOTIFY_DELAY_MILLIS);
  _num_posted++; // stats
  MESH_DEBUG_PRINTLN("room.post: next_post_idx=%d num_posted=%d push scheduled", next_post_idx,
                     _num_posted);
}

void MyMesh::pushPostToClient(ClientInfo *client, PostInfo &post) {
  MESH_DEBUG_PRINTLN("room.post: pushPostToClient text=%s", post.text);
  int len = 0;
  memcpy(&reply_data[len], &post.post_timestamp, 4);
  len += 4; // this is a PAST timestamp... but should be accepted by client

  uint8_t attempt;
  getRNG()->random(&attempt,
                   1); // need this for re-tries, so packet hash (and ACK) will be different
  reply_data[len++] = (TXT_TYPE_SIGNED_PLAIN << 2) | (attempt & 3); // 'signed' plain text

  // encode prefix of post.author.pub_key
  memcpy(&reply_data[len], post.author.pub_key, 4);
  len += 4; // just first 4 bytes

  int text_len = strlen(post.text);
  memcpy(&reply_data[len], post.text, text_len);
  len += text_len;

  // calc expected ACK reply
  mesh::Utils::sha256((uint8_t *)&client->extra.room.pending_ack, 4, reply_data, len,
                      client->id.pub_key, PUB_KEY_SIZE);
  client->extra.room.push_post_timestamp = post.post_timestamp;

  auto reply =
      createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, client->shared_secret, reply_data, len);
  if (reply) {
    if (client->out_path_len == OUT_PATH_UNKNOWN) {
      unsigned long delay_millis = 0;
      sendFloodScoped(default_scope, reply, delay_millis, _prefs.path_hash_mode + 1); // REVISIT
      client->extra.room.ack_timeout = futureMillis(PUSH_ACK_TIMEOUT_FLOOD);
    } else {
      sendDirect(reply, client->out_path, client->out_path_len);

      uint8_t path_hash_count = client->out_path_len & 63;
      client->extra.room.ack_timeout =
          futureMillis(PUSH_TIMEOUT_BASE + PUSH_ACK_TIMEOUT_FACTOR * (path_hash_count + 1));
    }
    _num_post_pushes++; // stats
  } else {
    client->extra.room.pending_ack = 0;
    MESH_DEBUG_PRINTLN("Unable to push post to client");
  }
}

uint8_t MyMesh::getUnsyncedCount(ClientInfo *client) {
  uint8_t count = 0;
  for (int k = 0; k < MAX_UNSYNCED_POSTS; k++) {
    if (posts[k].post_timestamp > client->extra.room.sync_since // is new post for this Client?
        && !posts[k].author.matches(client->id)) {              // don't push posts to the author
      count++;
    }
  }
  return count;
}

bool MyMesh::processAck(const uint8_t *data) {
  for (int i = 0; i < acl.getNumClients(); i++) {
    auto client = acl.getClientByIdx(i);
    if (client->extra.room.pending_ack &&
        memcmp(data, &client->extra.room.pending_ack, 4) == 0) { // got an ACK from Client!
      client->extra.room.pending_ack = 0; // clear this, so next push can happen
      client->extra.room.push_failures = 0;
      client->extra.room.sync_since =
          client->extra.room
              .push_post_timestamp; // advance Client's SINCE timestamp, to sync next post
      return true;
    }
  }
  return false;
}

mesh::Packet *MyMesh::createSelfAdvert() {
  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  uint8_t app_data_len = _cli.buildAdvertData(ADV_TYPE_ROOM, app_data);

  return createAdvert(self_id, app_data, app_data_len);
}

File MyMesh::openAppend(const char *fname) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return _fs->open(fname, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return _fs->open(fname, "a");
#else
  return _fs->open(fname, "a", true);
#endif
}

int MyMesh::handleRequest(ClientInfo *sender, uint32_t sender_timestamp, uint8_t *payload,
                          size_t payload_len) {
  // uint32_t now = getRTCClock()->getCurrentTimeUnique();
  // memcpy(reply_data, &now, 4);   // response packets always prefixed with timestamp
  memcpy(reply_data, &sender_timestamp,
         4); // reflect sender_timestamp back in response packet (kind of like a 'tag')

  if (payload[0] == REQ_TYPE_GET_STATUS) {
    ServerStats stats;
    stats.batt_milli_volts = board.getBattMilliVolts();
    stats.curr_tx_queue_len = _mgr->getOutboundTotal();
    stats.noise_floor = (int16_t)_radio->getNoiseFloor();
    stats.last_rssi = (int16_t)radio_driver.getLastRSSI();
    stats.n_packets_recv = radio_driver.getPacketsRecv();
    stats.n_packets_sent = radio_driver.getPacketsSent();
    stats.total_air_time_secs = getTotalAirTime() / 1000;
    stats.total_up_time_secs = uptime_millis / 1000;
    stats.n_sent_flood = getNumSentFlood();
    stats.n_sent_direct = getNumSentDirect();
    stats.n_recv_flood = getNumRecvFlood();
    stats.n_recv_direct = getNumRecvDirect();
    stats.err_events = _err_flags;
    stats.last_snr = (int16_t)(radio_driver.getLastSNR() * 4);
    stats.n_direct_dups = std::min<uint32_t>(((SimpleMeshTables *)getTables())->getNumDirectDups(), 0xFFFF);
    stats.n_flood_dups = std::min<uint32_t>(((SimpleMeshTables *)getTables())->getNumFloodDups(), 0xFFFF);
    stats.n_posted = _num_posted;
    stats.n_post_push = _num_post_pushes;

    memcpy(&reply_data[4], &stats, sizeof(stats));
    return 4 + sizeof(stats);
  }
  if (payload[0] == REQ_TYPE_GET_TELEMETRY_DATA) {
    uint8_t perm_mask = ~(
        payload[1]); // NEW: first reserved byte (of 4), is now inverse mask to apply to permissions

    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
    // query other sensors -- target specific
    if ((sender->permissions & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST) {
      perm_mask = 0x00; // just base telemetry allowed
    }
    sensors.querySensors(perm_mask, telemetry);

    // This default temperature will be overridden by external sensors (if any)
    float temperature = board.getMCUTemperature();
    if (!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may
                               // return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
    }

    uint8_t tlen = telemetry.getSize();
    memcpy(&reply_data[4], telemetry.getBuffer(), tlen);
    return 4 + tlen; // reply_len
  }
  if (payload[0] == REQ_TYPE_GET_ACCESS_LIST && sender->isAdmin()) {
    uint8_t res1 = payload[1]; // reserved for future  (extra query params)
    uint8_t res2 = payload[2];
    if (res1 == 0 && res2 == 0) {
      uint8_t ofs = 4;
      for (int i = 0; i < acl.getNumClients() && ofs + 7 <= sizeof(reply_data) - 4; i++) {
        auto c = acl.getClientByIdx(i);
        if (!c->isAdmin())
          continue; // skip non-Admin entries
        memcpy(&reply_data[ofs], c->id.pub_key, 6);
        ofs += 6; // just 6-byte pub_key prefix
        reply_data[ofs++] = c->permissions;
      }
      return ofs;
    }
  }
  return 0; // unknown command
}

void MyMesh::logRxRaw(float snr, float rssi, const uint8_t raw[], int len) {
#if MESH_PACKET_LOGGING
  Serial.print(getLogDateTime());
  Serial.print(" RAW: ");
  mesh::Utils::printHex(Serial, raw, len);
  Serial.println();
#endif
}

void MyMesh::logRx(mesh::Packet *pkt, int len, float score) {
  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": RX, len=%d (type=%d, route=%s, payload_len=%d) SNR=%d RSSI=%d score=%d", len,
               pkt->getPayloadType(), pkt->isRouteDirect() ? "D" : "F", pkt->payload_len,
               (int)_radio->getLastSNR(), (int)_radio->getLastRSSI(), (int)(score * 1000));

      if (pkt->getPayloadType() == PAYLOAD_TYPE_PATH || pkt->getPayloadType() == PAYLOAD_TYPE_REQ ||
          pkt->getPayloadType() == PAYLOAD_TYPE_RESPONSE ||
          pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG) {
        f.printf(" [%02X -> %02X]\n", (uint32_t)pkt->payload[1], (uint32_t)pkt->payload[0]);
      } else {
        f.printf("\n");
      }
      f.close();
    }
  }
}
void MyMesh::logTx(mesh::Packet *pkt, int len) {
#ifdef DEBUG
  Serial.printf("RADIO TX DONE ms=%lu type=%u route=%s len=%d\n", (unsigned long)millis(),
                (unsigned)pkt->getPayloadType(), pkt->isRouteDirect() ? "direct" : "flood", len);
#endif
  if (pkt->isRouteDirect() && pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG) {
#ifdef DEBUG
    printRoomPath("  TX return path", pkt->path, pkt->path_len);
#endif
  }

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": TX, len=%d (type=%d, route=%s, payload_len=%d)", len, pkt->getPayloadType(),
               pkt->isRouteDirect() ? "D" : "F", pkt->payload_len);

      if (pkt->getPayloadType() == PAYLOAD_TYPE_PATH || pkt->getPayloadType() == PAYLOAD_TYPE_REQ ||
          pkt->getPayloadType() == PAYLOAD_TYPE_RESPONSE ||
          pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG) {
        f.printf(" [%02X -> %02X]\n", (uint32_t)pkt->payload[1], (uint32_t)pkt->payload[0]);
      } else {
        f.printf("\n");
      }
      f.close();
    }
  }
}
void MyMesh::logTxFail(mesh::Packet *pkt, int len) {
#ifdef DEBUG
  Serial.printf("RADIO TX FAIL ms=%lu type=%u route=%s len=%d\n", (unsigned long)millis(),
                (unsigned)pkt->getPayloadType(), pkt->isRouteDirect() ? "direct" : "flood", len);
#endif

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": TX FAIL!, len=%d (type=%d, route=%s, payload_len=%d)\n", len,
               pkt->getPayloadType(), pkt->isRouteDirect() ? "D" : "F", pkt->payload_len);
      f.close();
    }
  }
}

int MyMesh::calcRxDelay(float score, uint32_t air_time) const {
  if (_prefs.rx_delay_base <= 0.0f)
    return 0;
  return (int)((pow(_prefs.rx_delay_base, 0.85f - score) - 1.0) * air_time);
}

const char *MyMesh::getLogDateTime() {
  static char tmp[32];
  uint32_t now = getRTCClock()->getCurrentTime();
  DateTime dt = DateTime(now);
  sprintf(tmp, "%02d:%02d:%02d - %d/%d/%d U", dt.hour(), dt.minute(), dt.second(), dt.day(),
          dt.month(), dt.year());
  return tmp;
}

uint32_t MyMesh::getRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) *
                _prefs.tx_delay_factor);
  return getRNG()->nextInt(0, 5 * t + 1);
}
uint32_t MyMesh::getDirectRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) *
                _prefs.direct_tx_delay_factor);
  return getRNG()->nextInt(0, 5 * t + 1);
}

bool MyMesh::allowPacketForward(const mesh::Packet *packet) {
  if (_prefs.disable_fwd)
    return false;
  if (packet->isRouteFlood() &&
      mesh::isFloodHopLimitExceeded(packet, _prefs.flood_max, _prefs.flood_max_unscoped,
                                    _prefs.flood_max_advert)) {
    return false;
  }
  return true;
}

mesh::DispatcherAction MyMesh::onRecvPacket(mesh::Packet *pkt) {
  if (pkt->getRouteType() == ROUTE_TYPE_TRANSPORT_FLOOD) {
    recv_pkt_region = region_map.findMatch(pkt, REGION_DENY_FLOOD);
  } else if (pkt->getRouteType() == ROUTE_TYPE_FLOOD) {
    if (region_map.getWildcard().flags & REGION_DENY_FLOOD) {
      recv_pkt_region = NULL;
    } else {
      recv_pkt_region = &region_map.getWildcard();
    }
  } else {
    recv_pkt_region = NULL;
  }
  return Mesh::onRecvPacket(pkt);
}

void MyMesh::onAnonDataRecv(mesh::Packet *packet, const uint8_t *secret,
                            const mesh::Identity &sender, uint8_t *data, size_t len) {
#ifdef RCLI
  if (len < 8) return;
#endif
  if (packet->getPayloadType() ==
      PAYLOAD_TYPE_ANON_REQ) { // received an initial request by a possible admin
                               // client (unknown at this stage)
    uint32_t sender_timestamp, sender_sync_since;
    memcpy(&sender_timestamp, data, 4);
    memcpy(&sender_sync_since, &data[4], 4); // sender's "sync messags SINCE x" timestamp

    data[len] = 0; // ensure null terminator

    ClientInfo *client = NULL;
    if (data[8] == 0) { // blank password, just check if sender is in ACL
      client = acl.getClient(sender.pub_key, PUB_KEY_SIZE);
      if (client == NULL) {
#if MESH_DEBUG
        MESH_DEBUG_PRINTLN("Login, sender not in ACL");
#endif
      }
    }
    if (client == NULL) {
      uint8_t perm;
      if (strcmp((char *)&data[8], _prefs.password) == 0) { // check for valid admin password
        perm = PERM_ACL_ADMIN;
      } else {
        if (strcmp((char *)&data[8], _prefs.guest_password) ==
            0) { // check the room/public password
          perm = PERM_ACL_READ_WRITE;
        } else if (_prefs.allow_read_only) {
          perm = PERM_ACL_GUEST;
        } else {
          MESH_DEBUG_PRINTLN("Incorrect room password");
          return; // no response. Client will timeout
        }
      }

      client = acl.putClient(sender, 0);  // add to known clients (if not already known)
      if (client == NULL) return;

      if (sender_timestamp <= client->last_timestamp) {
        MESH_DEBUG_PRINTLN("possible replay attack!");
        return;
      }

      MESH_DEBUG_PRINTLN("Login success!");
      client->last_timestamp = sender_timestamp;
      client->extra.room.sync_since = sender_sync_since;
      client->extra.room.pending_ack = 0;
      client->extra.room.push_failures = 0;

      client->permissions &= ~0x03;
      client->permissions |= perm;
      memcpy(client->shared_secret, secret, PUB_KEY_SIZE);

      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
    }
    client->last_activity = getRTCClock()->getCurrentTime();

    if (packet->isRouteFlood()) {
#ifdef DEBUG
      Serial.printf("LOGIN resets return path ms=%lu client=%02X%02X%02X%02X\n",
                    (unsigned long)millis(), (unsigned)client->id.pub_key[0],
                    (unsigned)client->id.pub_key[1], (unsigned)client->id.pub_key[2],
                    (unsigned)client->id.pub_key[3]);
#endif

#ifdef DEBUG
      printRoomPath("  discarded", client->out_path, client->out_path_len);
#endif

      client->out_path_len = OUT_PATH_UNKNOWN;
    }

    uint32_t now = getRTCClock()->getCurrentTimeUnique();
    memcpy(reply_data, &now, 4); // response packets always prefixed with timestamp
    // TODO: maybe reply with count of messages waiting to be synced for THIS client?
    reply_data[4] = RESP_SERVER_LOGIN_OK;
    reply_data[5] = 0; // Legacy: was recommended keep-alive interval (secs / 16)
    reply_data[6] = (client->isAdmin() ? 1 : (client->permissions == 0 ? 2 : 0));
    // LEGACY: reply_data[7] = getUnsyncedCount(client);
    reply_data[7] = client->permissions; // NEW
    getRNG()->random(&reply_data[8], 4); // random blob to help packet-hash uniqueness
    reply_data[12] = FIRMWARE_VER_LEVEL; // New field
#ifdef RCLI
    size_t login_reply_len = _rcli.login(*this, sender, data, len, 8, reply_data, 13);
#else
    const size_t login_reply_len = 13;
#endif

    sendLoginEnvironment(client, packet->getPathHashSize());
    next_push = futureMillis(
        PUSH_NOTIFY_DELAY_MILLIS); // delay next push, give RESPONSE packet time to arrive first

    if (packet->isRouteFlood()) {
      // let this sender know path TO here, so they can use sendDirect(), and ALSO encode the
      // response
      mesh::Packet *path =
          createPathReturn(sender, client->shared_secret, packet->path, packet->path_len,
                           PAYLOAD_TYPE_RESPONSE, reply_data, login_reply_len);
      if (path)
        sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
    } else {
      mesh::Packet *reply =
          createDatagram(PAYLOAD_TYPE_RESPONSE, sender, client->shared_secret, reply_data, login_reply_len);
      if (reply) {
        if (client->out_path_len != OUT_PATH_UNKNOWN) { // we have an out_path, so send DIRECT
          sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
        } else {
          sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
        }
      }
    }
  }
}

int MyMesh::searchPeersByHash(const uint8_t *hash) {
  int n = 0;
  for (int i = 0; i < acl.getNumClients(); i++) {
    if (acl.getClientByIdx(i)->id.isHashMatch(hash)) {
      matching_peer_indexes[n++] =
          i; // store the INDEXES of matching contacts (for subsequent 'peer' methods)
    }
  }
  return n;
}

void MyMesh::getPeerSharedSecret(uint8_t *dest_secret, int peer_idx) {
  int i = matching_peer_indexes[peer_idx];
  if (i >= 0 && i < acl.getNumClients()) {
    // lookup pre-calculated shared_secret
    memcpy(dest_secret, acl.getClientByIdx(i)->shared_secret, PUB_KEY_SIZE);
  } else {
    MESH_DEBUG_PRINTLN("getPeerSharedSecret: Invalid peer idx: %d", i);
  }
}

void MyMesh::onPeerDataRecv(mesh::Packet *packet, uint8_t type, int sender_idx,
                            const uint8_t *secret, uint8_t *data, size_t len) {
  int i = matching_peer_indexes[sender_idx];
  if (i < 0 || i >= acl.getNumClients()) { // get from our known_clients table (sender SHOULD
                                           // already be known in this context)
    MESH_DEBUG_PRINTLN("onPeerDataRecv: invalid peer idx: %d", i);
    return;
  }
  auto client = acl.getClientByIdx(i);
#ifdef RCLI
  if (_rcli.handle(*this, client, packet, type, data, len, millis())) return;
#endif
  if (type == PAYLOAD_TYPE_TXT_MSG && len > 5) { // a CLI command or new Post
    uint32_t sender_timestamp;
    memcpy(&sender_timestamp, data, 4); // timestamp (by sender's RTC clock - which could be wrong)
    uint8_t flags = (data[4] >> 2);     // message attempt number, and other flags
#ifdef DEBUG
    Serial.printf("ROOM RX peer=%d role=%u type=%u "
                  "msg=%lu previous=%lu delta=%lld\n",
                  i, (unsigned)(client->permissions & PERM_ACL_ROLE_MASK), (unsigned)flags,
                  (unsigned long)sender_timestamp, (unsigned long)client->last_timestamp,
                  (long long)sender_timestamp - (long long)client->last_timestamp);
#endif

    if ((flags == TXT_TYPE_CLI_DATA || flags == TXT_TYPE_CLI_COMMAND) &&
        resendCachedCli(client, sender_timestamp, flags, &data[5], len - 5,
                        packet->getPathHashSize())) {
      return;
    }
    if (!(flags == TXT_TYPE_PLAIN || flags == TXT_TYPE_CLI_DATA || flags == TXT_TYPE_CLI_COMMAND)) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: unsupported command flags received: flags=%02x", (uint32_t)flags);
    } else if (!mesh::isValidUtf8TextAndPadding(&data[5], len - 5)) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: invalid text payload! (id prefix: %02X:%02X)", client->id.pub_key[0], client->id.pub_key[1]);
      _err_flags |= ERR_EVENT_DIAG1;   // report in next Get Stats
    } else if (_reply_echo.matches(data, 5 + strnlen((const char *)&data[5], len - 5))) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: text is our own CLI reply");
    } else if (sender_timestamp >= client->last_timestamp) { // prevent replay attacks, but send Acks for retries
      bool is_retry = (sender_timestamp == client->last_timestamp);
      client->last_timestamp = sender_timestamp;

      uint32_t now = getRTCClock()->getCurrentTimeUnique();
      client->last_activity = now;
      client->extra.room.push_failures = 0; // reset so push can resume (if prev failed)

      // len can be > original length, but 'text' will be padded with zeroes
      data[len] = 0; // need to make a C string again, with null terminator

      uint32_t ack_hash; // calc truncated hash of the message timestamp + text + sender pub_key, to
                         // prove to sender that we got it
      mesh::Utils::sha256((uint8_t *)&ack_hash, 4, data, 5 + strlen((char *)&data[5]),
                          client->id.pub_key, PUB_KEY_SIZE);

      // 5-byte datagram header + 3-byte reflected CLI prefix + 160-byte reply text + NUL
      uint8_t temp[169];
      bool send_ack;
      if (flags == TXT_TYPE_CLI_DATA || flags == TXT_TYPE_CLI_COMMAND) {
        if (client->isAdmin()) {
          if (is_retry) {
            temp[5] = 0; // no reply
          } else {
            CliReplyCacheEntry *cached =
                cacheCliRequest(client, sender_timestamp, flags, (const char *)&data[5]);

            handleCommand(sender_timestamp, (char *)&data[5], (char *)&temp[5]);

            temp[4] = (TXT_TYPE_CLI_DATA << 2);

            if (cached) {
              snprintf(cached->response, sizeof(cached->response), "%s", (const char *)&temp[5]);
            }
            send_ack = false;
          }
        } else {
          temp[5] = 0;      // no reply
          send_ack = false; // and no ACK...  user shoudn't be sending these
        }
      } else { // TXT_TYPE_PLAIN
        if ((client->permissions & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST) {
          temp[5] = 0;      // no reply
          send_ack = false; // no ACK
        } else {
          if (!is_retry) {
            addPost(client, (const char *)&data[5]);
          }
          temp[5] = 0; // no reply (ACK is enough)
          send_ack = true;
        }
      }

      uint32_t delay_millis;
      if (send_ack) {
        if (client->out_path_len == OUT_PATH_UNKNOWN) {
          mesh::Packet *ack = createAck(ack_hash);
          if (ack)
            sendFloodReply(ack, TXT_ACK_DELAY, packet->getPathHashSize());
          delay_millis = TXT_ACK_DELAY + REPLY_DELAY_MILLIS;
        } else {
          uint32_t d = TXT_ACK_DELAY;
          if (getExtraAckTransmitCount() > 0) {
            mesh::Packet *a1 = createMultiAck(ack_hash, 1);
            if (a1)
              sendDirect(a1, client->out_path, client->out_path_len, d);
            d += 300;
          }

          mesh::Packet *a2 = createAck(ack_hash);
          if (a2)
            sendDirect(a2, client->out_path, client->out_path_len, d);
          delay_millis = d + REPLY_DELAY_MILLIS;
        }
      } else {
        delay_millis = 0;
      }

      int text_len = strlen((char *)&temp[5]);
      if (flags == TXT_TYPE_CLI_DATA || flags == TXT_TYPE_CLI_COMMAND) {
#ifdef DEBUG
        Serial.printf("CLI RESULT peer=%d admin=%u retry=%u "
                      "reply_len=%d out_path=0x%02X\n",
                      i, (unsigned)client->isAdmin(), (unsigned)is_retry, text_len,
                      (unsigned)client->out_path_len);
#endif
      }
      if (text_len > 0) {
        if (now == sender_timestamp) {
          // WORKAROUND: the two timestamps need to be different, in the CLI view
          now++;
        }
        memcpy(temp, &now, 4); // mostly an extra blob to help make packet_hash unique
        _reply_echo.note(temp, 5 + text_len);

        auto reply = createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, secret, temp, 5 + text_len);
#ifdef DEBUG
        Serial.printf("CLI REPLY peer=%d allocated=%u route=%s delay=%lu\n", i,
                      (unsigned)(reply != nullptr),
                      client->out_path_len == OUT_PATH_UNKNOWN ? "flood" : "direct",
                      (unsigned long)(delay_millis + SERVER_RESPONSE_DELAY));
#endif
        if (reply) {
          if (client->out_path_len == OUT_PATH_UNKNOWN) {
            sendFloodReply(reply, delay_millis + SERVER_RESPONSE_DELAY, packet->getPathHashSize());
          } else {
            sendDirect(reply, client->out_path, client->out_path_len,
                       delay_millis + SERVER_RESPONSE_DELAY);
          }
        }
      }
    } else {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: possible replay attack detected");
    }
  } else if (type == PAYLOAD_TYPE_REQ && len >= 5) {
    uint32_t sender_timestamp;
    memcpy(&sender_timestamp, data, 4); // timestamp (by sender's RTC clock - which could be wrong)
    if (sender_timestamp < client->last_req_timestamp) { // prevent replay attacks
      MESH_DEBUG_PRINTLN("onPeerDataRecv: possible replay attack detected");
    } else {
      client->last_req_timestamp = sender_timestamp;

      uint32_t now = getRTCClock()->getCurrentTime();
      client->last_activity = now;          // <-- THIS will keep client connection alive
      client->extra.room.push_failures = 0; // reset so push can resume (if prev failed)

      if (data[4] == REQ_TYPE_KEEP_ALIVE && packet->isRouteDirect()) { // request type
        uint32_t forceSince = 0;
        if (len >= 9) {                     // optional - last post_timestamp client received
          memcpy(&forceSince, &data[5], 4); // NOTE: this may be 0, if part of decrypted PADDING!
        } else {
          memcpy(&data[5], &forceSince,
                 4); // make sure there are zeroes in payload (for ack_hash calc below)
        }
        if (forceSince > 0) {
          client->extra.room.sync_since = forceSince; // force-update the 'sync since'
        }

        client->extra.room.pending_ack = 0;

        // TODO: Throttle KEEP_ALIVE requests!
        // if client sends too quickly, evict()

        // RULE: only send keep_alive response DIRECT!
        if (client->out_path_len != OUT_PATH_UNKNOWN) {
          uint32_t ack_hash; // calc ACK to prove to sender that we got request
          mesh::Utils::sha256((uint8_t *)&ack_hash, 4, data, 9, client->id.pub_key, PUB_KEY_SIZE);

          auto reply = createAck(ack_hash);
          if (reply) {
            reply->payload[reply->payload_len++] =
                getUnsyncedCount(client); // NEW: add unsynced counter to end of ACK packet
            sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
          }
        }
      } else {
        int reply_len = handleRequest(client, sender_timestamp, &data[4], len - 4);
        if (reply_len > 0) { // valid command
          if (packet->isRouteFlood()) {
            // let this sender know path TO here, so they can use sendDirect(), and ALSO encode the
            // response
            mesh::Packet *path =
                createPathReturn(client->id, secret, packet->path, packet->path_len,
                                 PAYLOAD_TYPE_RESPONSE, reply_data, reply_len);
            if (path)
              sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
          } else {
            mesh::Packet *reply =
                createDatagram(PAYLOAD_TYPE_RESPONSE, client->id, secret, reply_data, reply_len);
            if (reply) {
              if (client->out_path_len != OUT_PATH_UNKNOWN) { // we have an out_path, so send DIRECT
                sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
              } else {
                sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
              }
            }
          }
        }
      }
    }
  }
}

bool MyMesh::onPeerPathRecv(mesh::Packet *packet, int sender_idx, const uint8_t *secret,
                            uint8_t *path, uint8_t path_len, uint8_t extra_type, uint8_t *extra,
                            uint8_t extra_len) {
  // TODO: prevent replay attacks
  int i = matching_peer_indexes[sender_idx];

  if (i >= 0 && i < acl.getNumClients()) { // get from our known_clients table (sender SHOULD
                                           // already be known in this context)
    MESH_DEBUG_PRINTLN("PATH to client, path_len=%d", (uint32_t)path_len);
    auto client = acl.getClientByIdx(i);

#ifdef DEBUG
    Serial.printf("PATH UPDATE peer=%d ms=%lu\n", i, (unsigned long)millis());
#endif

#ifdef DEBUG
    printRoomPath("  previous", client->out_path, client->out_path_len);
#endif

#ifdef DEBUG
    printRoomPath("  received", path, path_len);
#endif

    client->out_path_len = mesh::Packet::copyPath(client->out_path, path, path_len);

#ifdef DEBUG
    printRoomPath("  stored", client->out_path, client->out_path_len);
#endif
    client->last_activity = getRTCClock()->getCurrentTime();
  } else {
    MESH_DEBUG_PRINTLN("onPeerPathRecv: invalid peer idx: %d", i);
  }

  if (extra_type == PAYLOAD_TYPE_ACK && extra_len >= 4) {
    // also got an encoded ACK!
    processAck(extra);
  }

#ifdef RCLI
  if (extra_type == PAYLOAD_TYPE_ACK && extra_len >= 4) {
    uint32_t ack;
    memcpy(&ack, extra, 4);
    _rcli.ack(ack);
  }
#endif
  // NOTE: no reciprocal path send!!
  return false;
}

void MyMesh::onAckRecv(mesh::Packet *packet, uint32_t ack_crc) {
#ifdef RCLI
  if (_rcli.ack(ack_crc)) { packet->markDoNotRetransmit(); return; }
#endif
  if (processAck((uint8_t *)&ack_crc)) {
    packet->markDoNotRetransmit(); // ACK was for this node, so don't retransmit
  }
}

MyMesh::MyMesh(mesh::MainBoard &board, mesh::Radio &radio, mesh::MillisecondClock &ms,
               mesh::RNG &rng, mesh::RTCClock &rtc, mesh::MeshTables &tables)
    : mesh::Mesh(radio, ms, rng, rtc, *new StaticPoolPacketManager(32), tables),
      region_map(key_store), temp_map(key_store),
      _cli(board, rtc, sensors, region_map, acl, &_prefs, this), telemetry(MAX_PACKET_PAYLOAD - 4) {
  last_millis = 0;
  uptime_millis = 0;
  next_local_advert = next_flood_advert = 0;
  dirty_contacts_expiry = 0;
  _logging = false;
  region_load_active = false;
  set_radio_at = revert_radio_at = 0;
  recv_pkt_region = NULL;

  // defaults
  _prefs.airtime_factor = 1.0;
  _prefs.rx_delay_base = 0.0f;          // off by default, was 10.0
  _prefs.tx_delay_factor = 0.5f;        // was 0.25f;
  _prefs.direct_tx_delay_factor = 0.2f; // was zero
  StrHelper::strncpy(_prefs.node_name, ADVERT_NAME, sizeof(_prefs.node_name));
  _prefs.node_lat = ADVERT_LAT;
  _prefs.node_lon = ADVERT_LON;
  StrHelper::strncpy(_prefs.password, ADMIN_PASSWORD, sizeof(_prefs.password));
  _prefs.freq = LORA_FREQ;
  _prefs.sf = LORA_SF;
  _prefs.bw = LORA_BW;
  _prefs.cr = LORA_CR;
  _prefs.tx_power_dbm = LORA_TX_POWER;
  _prefs.disable_fwd = 1;
  _prefs.advert_interval = 1;        // default to 2 minutes for NEW installs
  _prefs.flood_advert_interval = 47; // 47 hours
  _prefs.flood_max = 64;
  _prefs.flood_max_unscoped = 64;
  _prefs.flood_max_advert = 8;
  _prefs.interference_threshold = 0; // disabled
  _prefs.cad_enabled = 0;            // hardware CAD before TX (off by default; 'set cad on')
#ifdef ROOM_PASSWORD
  StrHelper::strncpy(_prefs.guest_password, ROOM_PASSWORD, sizeof(_prefs.guest_password));
#endif

  // GPS defaults
  _prefs.gps_enabled = 0;
  _prefs.gps_interval = 0;
  _prefs.advert_loc_policy = ADVERT_LOC_PREFS;

#if defined(USE_SX1262) || defined(USE_SX1268)
#ifdef SX126X_RX_BOOSTED_GAIN
  _prefs.rx_boosted_gain = SX126X_RX_BOOSTED_GAIN;
#else
  _prefs.rx_boosted_gain = 1; // enabled by default;
#endif
#endif
  _prefs.radio_fem_rxgain = 1;
  _prefs.radio_fem_txgain = 0;

  next_post_idx = 0;
  next_client_idx = 0;
  next_push = 0;
  memset(posts, 0, sizeof(posts));
  _num_posted = _num_post_pushes = 0;

  memset(default_scope.key, 0, sizeof(default_scope.key));
}

void MyMesh::begin(FILESYSTEM *fs) {
  mesh::Mesh::begin();
  _fs = fs;
  loadDisplayNames();
  loadLoginEnvironmentSetting();
  // load persisted prefs
  _cli.loadPrefs(_fs);

  acl.load(_fs, self_id);
  region_map.load(_fs);

  // establish default-scope
  {
    RegionEntry *r = region_map.getDefaultRegion();
    if (r) {
      region_map.getTransportKeysFor(*r, &default_scope, 1);
    } else {
#ifdef DEFAULT_FLOOD_SCOPE_NAME
      r = region_map.findByName(DEFAULT_FLOOD_SCOPE_NAME);
      if (r == NULL) {
        r = region_map.putRegion(DEFAULT_FLOOD_SCOPE_NAME,
                                 0); // auto-create the default scope region
        if (r) {
          r->flags = 0;
        } // Allow-flood
      }
      if (r) {
        region_map.setDefaultRegion(r);
        region_map.getTransportKeysFor(*r, &default_scope, 1);
      }
#endif
    }
  }

  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_driver.setTxPower(_prefs.tx_power_dbm);
  radio_driver.setRxBoostedGainMode(_prefs.rx_boosted_gain);

  board.attachDynamicPrefs(_prefs.getCustom());

  updateAdvertTimer();
  updateFloodAdvertTimer();

  board.setAdcMultiplier(_prefs.adc_multiplier);

#if ENV_INCLUDE_GPS == 1
  applyGpsPrefs();
#endif
}

void MyMesh::sendFloodScoped(const TransportKey &scope, mesh::Packet *pkt, uint32_t delay_millis,
                             uint8_t path_hash_size) {
  if (scope.isNull()) {
    sendFlood(pkt, delay_millis, path_hash_size);
  } else {
    uint16_t codes[2];
    codes[0] = scope.calcTransportCode(pkt);
    codes[1] = 0; // REVISIT: set to 'home' Region, for sender/return region?
    sendFlood(pkt, codes, delay_millis, path_hash_size);
  }
}

void MyMesh::sendFloodReply(mesh::Packet *packet, unsigned long delay_millis,
                            uint8_t path_hash_size) {
  TransportKey req_scope;
  bool is_wildcard = recv_pkt_region != NULL && recv_pkt_region->isWildcard();
  bool req_scope_known = recv_pkt_region != NULL && !is_wildcard &&
                         region_map.getTransportKeysFor(*recv_pkt_region, &req_scope, 1) > 0;

  switch (mesh::chooseReplyScope(req_scope_known, is_wildcard, !default_scope.isNull())) {
  case mesh::REPLY_SCOPE_REQUEST:
    sendFloodScoped(req_scope, packet, delay_millis,
                    path_hash_size); // reply with same scope as request
    break;
  case mesh::REPLY_SCOPE_DEFAULT:
    // requester's scope is unknown: DIRECT request (no transport codes), or code matched no Region.
    // un-scoped would be dropped at hop 0 by repeaters running flood.max.unscoped=0
    sendFloodScoped(default_scope, packet, delay_millis, path_hash_size);
    break;
  case mesh::REPLY_SCOPE_NONE:
    sendFlood(packet, delay_millis, path_hash_size); // send un-scoped
    break;
  }
}

void MyMesh::applyTempRadioParams(float freq, float bw, uint8_t sf, uint8_t cr, int timeout_mins) {
  set_radio_at = futureMillis(
      2000); // give CLI reply some time to be sent back, before applying temp radio params
  pending_freq = freq;
  pending_bw = bw;
  pending_sf = sf;
  pending_cr = cr;

  revert_radio_at =
      futureMillis(2000 + timeout_mins * 60 * 1000); // schedule when to revert radio params
}

bool MyMesh::formatFileSystem() {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return InternalFS.format();
#elif defined(RP2040_PLATFORM)
  return LittleFS.format();
#elif defined(ESP32)
  return SPIFFS.format();
#else
#error "need to implement file system erase"
  return false;
#endif
}

void MyMesh::sendSelfAdvertisement(int delay_millis, bool flood) {
  mesh::Packet *pkt = createSelfAdvert();
  if (pkt) {
    if (flood) {
      sendFloodScoped(default_scope, pkt, delay_millis, _prefs.path_hash_mode + 1);
    } else {
      sendZeroHop(pkt, delay_millis);
    }
  } else {
    MESH_DEBUG_PRINTLN("ERROR: unable to create advertisement packet!");
  }
}

void MyMesh::updateAdvertTimer() {
  if (_prefs.advert_interval > 0) { // schedule local advert timer
    next_local_advert = futureMillis((uint32_t)_prefs.advert_interval * 2 * 60 * 1000);
  } else {
    next_local_advert = 0; // stop the timer
  }
}
void MyMesh::updateFloodAdvertTimer() {
  if (_prefs.flood_advert_interval > 0) { // schedule flood advert timer
    next_flood_advert = futureMillis(((uint32_t)_prefs.flood_advert_interval) * 60 * 60 * 1000);
  } else {
    next_flood_advert = 0; // stop the timer
  }
}

void MyMesh::dumpLogFile() {
#if defined(RP2040_PLATFORM)
  File f = _fs->open(PACKET_LOG_FILE, "r");
#else
  File f = _fs->open(PACKET_LOG_FILE);
#endif
  if (f) {
    while (f.available()) {
      int c = f.read();
      if (c < 0)
        break;
      Serial.print((char)c);
    }
    f.close();
  }
}

void MyMesh::setTxPower(int8_t power_dbm) { radio_driver.setTxPower(power_dbm); }

bool MyMesh::setRxBoostedGain(bool enable) { return radio_driver.setRxBoostedGainMode(enable); }

void MyMesh::saveIdentity(const mesh::LocalIdentity &new_id) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  IdentityStore store(*_fs, "");
#elif defined(ESP32)
  IdentityStore store(*_fs, "/identity");
#elif defined(RP2040_PLATFORM)
  IdentityStore store(*_fs, "/identity");
#else
#error "need to define saveIdentity()"
#endif
  store.save("_main", new_id);
}

void MyMesh::startRegionsLoad() {
  temp_map.resetFrom(region_map); // rebuild regions in a temp instance
  memset(load_stack, 0, sizeof(load_stack));
  load_stack[0] = &temp_map.getWildcard();
  region_load_active = true;
}

bool MyMesh::saveRegions() { return region_map.save(_fs); }

void MyMesh::onDefaultRegionChanged(const RegionEntry *r) {
  if (r) {
    region_map.getTransportKeysFor(*r, &default_scope, 1);
  } else {
    memset(default_scope.key, 0, sizeof(default_scope.key));
  }
}

void MyMesh::clearStats() {
  radio_driver.resetStats();
  resetStats();
  ((SimpleMeshTables *)getTables())->resetStats();
}

void MyMesh::formatStatsReply(char *reply) {
  StatsFormatHelper::formatCoreStats(reply, board, *_ms, _err_flags, _mgr);
}

void MyMesh::formatRadioStatsReply(char *reply) {
  StatsFormatHelper::formatRadioStats(reply, _radio, radio_driver, getTotalAirTime(),
                                      getReceiveAirTime());
}

void MyMesh::formatPacketStatsReply(char *reply) {
  StatsFormatHelper::formatPacketStats(reply, radio_driver, getNumSentFlood(), getNumSentDirect(),
                                       getNumRecvFlood(), getNumRecvDirect());
}

void MyMesh::handleCommand(uint32_t sender_timestamp, char *command, char *reply) {
  if (region_load_active) {
    if (StrHelper::isBlank(command)) { // empty/blank line, signal to terminate 'load' operation
      region_map = temp_map;           // copy over the temp instance as new current map
      region_load_active = false;

      sprintf(reply, "OK - loaded %d regions", region_map.getCount());
    } else {
      char *np = command;
      while (*np == ' ')
        np++; // skip indent
      int indent = np - command;

      char *ep = np;
      while (RegionMap::is_name_char(*ep))
        ep++;
      if (*ep) {
        *ep++ = 0;
      } // set null terminator for end of name

      while (*ep && *ep != 'F')
        ep++; // look for (optional) flags

      if (indent > 0 && indent < 8 && strlen(np) > 0) {
        auto parent = load_stack[indent - 1];
        if (parent) {
          auto old = region_map.findByName(np);
          auto nw = temp_map.putRegion(
              np, parent->id,
              old ? old->id : 0); // carry-over the current ID (if name already exists)
          if (nw) {
            nw->flags = old ? old->flags
                            : (*ep == 'F' ? 0 : REGION_DENY_FLOOD); // carry-over flags from curr

            load_stack[indent] = nw; // keep pointers to parent regions, to resolve parent_id's
          }
        }
      }
      reply[0] = 0;
    }
    return;
  }

  while (*command == ' ')
    command++; // skip leading spaces

  if (strlen(command) > 4 && command[2] == '|') { // optional prefix (for companion radio CLI)
    memcpy(reply, command, 3);                    // reflect the prefix back
    reply += 3;
    command += 3;
  }

  if (strcmp(command, "get env.login") == 0) {
    strcpy(reply, _loginEnvironmentEnabled ? "> on" : "> off");
    return;
  }
  if (strncmp(command, "set env.login", 13) == 0 && (command[13] == ' ' || command[13] == '\0')) {
    if (strcmp(command, "set env.login on") != 0 && strcmp(command, "set env.login off") != 0) {
      strcpy(reply, "ERR: use set env.login on|off");
      return;
    }
    const bool enabled = strcmp(command, "set env.login on") == 0;
    if (!saveLoginEnvironmentSetting(enabled)) {
      strcpy(reply, "ERR: could not save env.login");
      return;
    }
    _loginEnvironmentEnabled = enabled;
    strcpy(reply, "OK");
    return;
  }

  if (memcmp(command, "setperm ", 8) == 0) { // format:  setperm {pubkey-hex} {permissions-int8}
    char *hex = &command[8];
    char *sp = strchr(hex, ' '); // look for separator char
    if (sp == NULL) {
      strcpy(reply, "Err - bad params");
    } else {
      *sp++ = 0; // replace space with null terminator

      uint8_t pubkey[PUB_KEY_SIZE];
      int hex_len = min(sp - hex, PUB_KEY_SIZE * 2);
      if (mesh::Utils::fromHex(pubkey, hex_len / 2, hex)) {
        uint8_t perms = atoi(sp);
        if (acl.applyPermissions(self_id, pubkey, hex_len / 2, perms)) {
          dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY); // trigger acl.save()
          strcpy(reply, "OK");
        } else {
          strcpy(reply, "Err - invalid params");
        }
      } else {
        strcpy(reply, "Err - bad pubkey");
      }
    }
  } else if (sender_timestamp == 0 && strcmp(command, "get acl") == 0) {
    Serial.println("ACL:");
    for (int i = 0; i < acl.getNumClients(); i++) {
      auto c = acl.getClientByIdx(i);
      if (c->permissions == 0)
        continue; // skip deleted (or guest) entries

      Serial.printf("%02X ", c->permissions);
      mesh::Utils::printHex(Serial, c->id.pub_key, PUB_KEY_SIZE);
      Serial.printf("\n");
    }
    reply[0] = 0;
  } else if (strncmp(command, "room.post", 9) == 0) {
    char *msg = command + 9;
    while (*msg == ' ')
      msg++;
    if (*msg == 0) {
      snprintf(reply, MAX_POST_TEXT_LEN, "ERR empty message");
    } else {
      addSystemPost(msg);
      snprintf(reply, MAX_POST_TEXT_LEN, "OK");
    }
  } else if (memcmp(command, "set repeat on", 13) == 0) {
    strcpy(reply, "ERR - repeat now deprecated");
  } else {
    _cli.handleCommand(sender_timestamp, command, reply); // common CLI commands
  }
}

bool MyMesh::saveFilter(ClientInfo *client) {
  return client->isAdmin(); // only save Admins
}

void MyMesh::loop() {
  serviceDisplayNames();
  mesh::Mesh::loop();
#ifdef RCLI
  _rcli.loop(*this, millis());
#endif

  if (millisHasNowPassed(next_push) && acl.getNumClients() > 0) {
    // check for ACK timeouts
    for (int i = 0; i < acl.getNumClients(); i++) {
      auto c = acl.getClientByIdx(i);
      if (c->extra.room.pending_ack && millisHasNowPassed(c->extra.room.ack_timeout)) {
        c->extra.room.push_failures++;
        c->extra.room.pending_ack = 0; // reset  (TODO: keep prev expected_ack's in a list, incase
                                       // they arrive LATER, after we retry)
        MESH_DEBUG_PRINTLN("pending ACK timed out: push_failures: %d",
                           (uint32_t)c->extra.room.push_failures);
      }
    }
    // check next Round-Robin client, and sync next new post
    auto client = acl.getClientByIdx(next_client_idx);
    bool did_push = false;
    if (client->extra.room.pending_ack == 0 && client->last_activity != 0 &&
        client->extra.room.push_failures <
            3) { // not already waiting for ACK, AND not evicted, AND retries not max
      MESH_DEBUG_PRINTLN("loop - checking for client %02X", (uint32_t)client->id.pub_key[0]);
      uint32_t now = getRTCClock()->getCurrentTime();
      for (int k = 0, idx = next_post_idx; k < MAX_UNSYNCED_POSTS; k++) {
        auto p = &posts[idx];
        if (now >= p->post_timestamp + POST_SYNC_DELAY_SECS &&
            p->post_timestamp > client->extra.room.sync_since // is new post for this Client?
            && !p->author.matches(client->id)) {              // don't push posts to the author
          // push this post to Client, then wait for ACK
          pushPostToClient(client, *p);
          did_push = true;
          MESH_DEBUG_PRINTLN("loop - pushed to client %02X: %s", (uint32_t)client->id.pub_key[0],
                             p->text);
          break;
        }
        idx = (idx + 1) % MAX_UNSYNCED_POSTS; // wrap to start of cyclic queue
      }
    } else {
      MESH_DEBUG_PRINTLN("loop - skipping busy (or evicted) client %02X",
                         (uint32_t)client->id.pub_key[0]);
    }
    next_client_idx =
        (next_client_idx + 1) % acl.getNumClients(); // round robin polling for each client

    if (did_push) {
      next_push = futureMillis(SYNC_PUSH_INTERVAL);
    } else {
      // were no unsynced posts for curr client, so process next client much quicker! (in next
      // loop())
      next_push = futureMillis(SYNC_PUSH_INTERVAL / 8);
    }
  }

  if (next_flood_advert && millisHasNowPassed(next_flood_advert)) {
    mesh::Packet *pkt = createSelfAdvert();
    uint32_t delay_millis = 0;
    if (pkt)
      sendFloodScoped(default_scope, pkt, delay_millis, _prefs.path_hash_mode + 1);

    updateFloodAdvertTimer(); // schedule next flood advert
    updateAdvertTimer();      // also schedule local advert (so they don't overlap)
  } else if (next_local_advert && millisHasNowPassed(next_local_advert)) {
    mesh::Packet *pkt = createSelfAdvert();
    if (pkt)
      sendZeroHop(pkt);

    updateAdvertTimer(); // schedule next local advert
  }

  if (set_radio_at && millisHasNowPassed(set_radio_at)) { // apply pending (temporary) radio params
    set_radio_at = 0;                                     // clear timer
    radio_driver.setParams(pending_freq, pending_bw, pending_sf, pending_cr);
    MESH_DEBUG_PRINTLN("Temp radio params");
  }

  if (revert_radio_at && millisHasNowPassed(revert_radio_at)) { // revert radio params to orig
    revert_radio_at = 0;                                        // clear timer
    radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
    MESH_DEBUG_PRINTLN("Radio params restored");
  }

  // is pending dirty contacts write needed?
  if (dirty_contacts_expiry && millisHasNowPassed(dirty_contacts_expiry)) {
    acl.save(_fs, MyMesh::saveFilter);
    dirty_contacts_expiry = 0;
  }

  // TODO: periodically check for OLD/inactive entries in known_clients[], and evict

  // update uptime
  uint32_t now = millis();
  uptime_millis += now - last_millis;
  last_millis = now;
}

void MyMesh::sendLoginEnvironment(ClientInfo *client, uint8_t pathHashSize) {
  if (!client || !_loginEnvironmentEnabled)
    return;

  char message[128];
  formatEnvironment(message, sizeof(message), false);

  uint8_t payload[160];
  const uint32_t timestamp = getRTCClock()->getCurrentTimeUnique();

  memcpy(payload, &timestamp, 4);

  // Same signed-text format used for room posts.
  uint8_t attempt;
  getRNG()->random(&attempt, 1);
  payload[4] = (TXT_TYPE_SIGNED_PLAIN << 2) | (attempt & 3);

  // Attribute the private welcome message to this room.
  memcpy(payload + 5, self_id.pub_key, 4);

  const size_t textLength = strlen(message);
  memcpy(payload + 9, message, textLength);

  auto reply = createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, client->shared_secret, payload,
                              9 + textLength);

  if (!reply)
    return;

  // Give the login response time to arrive first.
  const uint32_t delayMillis = SERVER_RESPONSE_DELAY + 3000;

  if (client->out_path_len == OUT_PATH_UNKNOWN) {
    sendFloodReply(reply, delayMillis, pathHashSize);
  } else {
    sendDirect(reply, client->out_path, client->out_path_len, delayMillis);
  }
}
void MyMesh::loadDisplayNames() {
  memset(displayNames, 0, sizeof(displayNames));
  displayNameNext = 0;
  displayNamesDirty = false;

  // Try the current file, then the previous successful save.
  const char *paths[] = {"/room_names", "/room_names.bak"};

  for (unsigned candidate = 0; candidate < 2; ++candidate) {
#ifdef NRF52_PLATFORM
    File file = _fs->open(
        paths[candidate], Adafruit_LittleFS_Namespace::FILE_O_READ);
#else
    File file = _fs->open(paths[candidate], "r");
#endif
    if (!file)
      continue;

    // Format: magic/version, next slot, then 64 records.
    // Each record is: used byte, public key, 32-byte name.
    const size_t expectedSize = 5 + 64 * (1 + PUB_KEY_SIZE + 32);

    uint8_t header[5];
    bool valid = file.size() == expectedSize;

    if (valid) {
      valid = file.read(header, sizeof(header)) == sizeof(header);
    }

    if (valid) {
      valid = memcmp(header, "RN01", 4) == 0 && header[4] < 64;
    }

    memset(displayNames, 0, sizeof(displayNames));

    for (int i = 0; valid && i < 64; ++i) {
      uint8_t used;
      DisplayNameEntry &entry = displayNames[i];

      valid = file.read(&used, 1) == 1;
      if (valid)
        valid = used <= 1;

      if (valid) {
        valid = file.read(entry.key, PUB_KEY_SIZE) == PUB_KEY_SIZE;
      }

      if (valid) {
        valid = file.read((uint8_t *)entry.name, sizeof(entry.name)) == sizeof(entry.name);
      }

      if (valid) {
        valid = memchr(entry.name, '\0', sizeof(entry.name)) != nullptr;
      }

      if (valid)
        entry.used = used != 0;
    }

    file.close();

    if (valid) {
      displayNameNext = header[4];

      // Restore the main file later if backup recovery was needed.
      if (candidate == 1)
        markDisplayNamesDirty();
      return;
    }
  }

  // Missing or invalid files: start with an empty cache.
  memset(displayNames, 0, sizeof(displayNames));
  displayNameNext = 0;
}

bool MyMesh::saveDisplayNames() {
  const char *current = "/room_names";
  const char *temporary = "/room_names.tmp";
  const char *backup = "/room_names.bak";

#ifdef NRF52_PLATFORM
  // Start with an empty temporary file.
  if (_fs->exists(temporary) && !_fs->remove(temporary)) {
    return false;
  }
  File file = _fs->open(
      temporary, Adafruit_LittleFS_Namespace::FILE_O_WRITE);
#else
  File file = _fs->open(temporary, "w", true);
#endif
  if (!file)
    return false;

  uint8_t header[5] = {'R', 'N', '0', '1', (uint8_t)displayNameNext};

  bool success = file.write(header, sizeof(header)) == sizeof(header);

  for (int i = 0; success && i < 64; ++i) {
    const DisplayNameEntry &entry = displayNames[i];
    uint8_t used = entry.used ? 1 : 0;

    success = file.write(&used, 1) == 1;

    if (success) {
      success = file.write(entry.key, PUB_KEY_SIZE) == PUB_KEY_SIZE;
    }

    if (success) {
      success = file.write((const uint8_t *)entry.name, sizeof(entry.name)) == sizeof(entry.name);
    }
  }

  file.flush();
  file.close();

  if (!success) {
    _fs->remove(temporary);
    return false;
  }

  // Keep the old file until the replacement is fully written.
  if (_fs->exists(current)) {
    if (_fs->exists(backup) && !_fs->remove(backup)) {
      return false;
    }

    if (!_fs->rename(current, backup)) {
      return false;
    }
  }

  if (!_fs->rename(temporary, current)) {
    // Leave the backup available for recovery on reboot.
    return false;
  }

  return true;
}

void MyMesh::serviceDisplayNames() {
  if (!displayNamesDirty)
    return;

  const uint32_t now = millis();

  if (uint32_t(now - displayNamesDirtySince) < 30000UL) {
    return;
  }

  if (saveDisplayNames()) {
    displayNamesDirty = false;
  } else {
    // Retry later instead of repeatedly writing every loop.
    displayNamesDirtySince = now;
  }
}

// new cache code
MyMesh::CliReplyCacheEntry *MyMesh::cacheCliRequest(ClientInfo *client, uint32_t timestamp,
                                                    uint8_t textType, const char *command) {
  if (strlen(command) >= sizeof(cliReplyCache[0].command)) {
    return nullptr;
  }

  CliReplyCacheEntry &entry = cliReplyCache[cliReplyCacheNext];
  cliReplyCacheNext = (cliReplyCacheNext + 1) % (sizeof(cliReplyCache) / sizeof(cliReplyCache[0]));

  entry.valid = false;
  memcpy(entry.key, client->id.pub_key, PUB_KEY_SIZE);
  entry.requestTime = timestamp;
  entry.textType = textType;
  entry.savedAt = millis();
  entry.lastRetryAt = entry.savedAt - 2000UL;

  // Capture BEFORE handleCommand(), which may modify its input.
  snprintf(entry.command, sizeof(entry.command), "%s", command);
  entry.response[0] = '\0';
  entry.valid = true;

  return &entry;
}

bool MyMesh::resendCachedCli(ClientInfo *client, uint32_t timestamp, uint8_t textType,
                             const uint8_t *command, size_t available, uint8_t pathHashSize) {
  if (!client->isAdmin())
    return false;

  // Incoming encrypted payload may contain trailing zero padding.
  size_t commandLength = 0;
  while (commandLength < available && command[commandLength] != 0) {
    ++commandLength;
  }

  if (commandLength >= sizeof(cliReplyCache[0].command)) {
    return false;
  }

  const uint32_t nowMillis = millis();

  for (auto &entry : cliReplyCache) {
    if (!entry.valid)
      continue;

    if (uint32_t(nowMillis - entry.savedAt) >= 120000UL) {
      entry.valid = false;
      continue;
    }

    if (entry.requestTime != timestamp || entry.textType != textType ||
        memcmp(entry.key, client->id.pub_key, PUB_KEY_SIZE) != 0 ||
        strlen(entry.command) != commandLength ||
        memcmp(entry.command, command, commandLength) != 0) {
      continue;
    }

    // Exact cached request: never execute it again.
    if (entry.response[0] == '\0')
      return true;

    // Avoid flooding repeatedly for closely spaced duplicates.
    if (uint32_t(nowMillis - entry.lastRetryAt) < 2000UL) {
      return true;
    }

    uint8_t payload[166];
    const uint32_t replyTime = getRTCClock()->getCurrentTimeUnique();

    memcpy(payload, &replyTime, 4);
    payload[4] = TXT_TYPE_CLI_DATA << 2;

    const size_t responseLength = strlen(entry.response);
    memcpy(payload + 5, entry.response, responseLength);

    auto reply = createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, client->shared_secret, payload,
                                5 + responseLength);

    entry.lastRetryAt = nowMillis;

    if (reply) {
#ifdef DEBUG
      Serial.printf("CLI CACHE: request=%lu resend by flood\n", (unsigned long)timestamp);
#endif

      sendFloodReply(reply, SERVER_RESPONSE_DELAY, pathHashSize);
    } else {
#ifdef DEBUG
      Serial.println("CLI CACHE: packet allocation failed");
#endif
    }

    // Do not move last_timestamp backwards or rerun the command.
    return true;
  }

  return false;
}

// A separate versioned file avoids changing the upstream preferences layout.
void MyMesh::loadLoginEnvironmentSetting() {
  _loginEnvironmentEnabled = true;
  const char *paths[] = {"/room_env", "/room_env.bak"};
  for (const char *path : paths) {
#ifdef NRF52_PLATFORM
    File file = _fs->open(
        path, Adafruit_LittleFS_Namespace::FILE_O_READ);
#else
    File file = _fs->open(path, "r");
#endif
    if (!file)
      continue;
    uint8_t data[5];
    const bool valid = file.size() == sizeof(data) &&
                       file.read(data, sizeof(data)) == sizeof(data) &&
                       memcmp(data, "ENV1", 4) == 0 && data[4] <= 1;
    file.close();
    if (valid) {
      _loginEnvironmentEnabled = data[4] != 0;
      return;
    }
  }
}

bool MyMesh::saveLoginEnvironmentSetting(bool enabled) {
  const char *current = "/room_env";
  const char *temporary = "/room_env.tmp";
  const char *backup = "/room_env.bak";
  uint8_t data[5] = {'E', 'N', 'V', '1', (uint8_t)enabled};
#ifdef NRF52_PLATFORM
  // Start with an empty temporary file.
  if (_fs->exists(temporary) && !_fs->remove(temporary)) {
    return false;
  }
  File file = _fs->open(
      temporary, Adafruit_LittleFS_Namespace::FILE_O_WRITE);
#else
  File file = _fs->open(temporary, "w", true);
#endif
  if (!file)
    return false;
  const bool success = file.write(data, sizeof(data)) == sizeof(data);
  file.flush();
  file.close();
  if (!success) {
    _fs->remove(temporary);
    return false;
  }
  if (_fs->exists(current)) {
    if (_fs->exists(backup) && !_fs->remove(backup))
      return false;
    if (!_fs->rename(current, backup))
      return false;
  }
  if (!_fs->rename(temporary, current)) {
    if (_fs->exists(backup))
      _fs->rename(backup, current);
    return false;
  }
  return true;
}
