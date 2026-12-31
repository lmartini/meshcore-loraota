#pragma once
#ifdef RCLI
#include <Mesh.h>
#include <stdio.h>

#include "ClientACL.h"
#include "ReliableCLI.h"
#include "TxtDataHelpers.h"
#ifdef MESHCORE_ESP32_LORA_OTA
#include "esp32/LoraOTA.h"
#endif

namespace rcli {
// Host grants friendship and supplies executeReliableCLI() for its CLI dispatcher.
template <class Host>
class Server {
  Sessions sessions;
  Replies replies;

  void legacyFlood(Host& host, ClientInfo* client, uint32_t timestamp, const char* text,
                   uint8_t hashSize) {
    uint8_t data[166];
    put32(data, timestamp);
    data[4] = TXT_TYPE_CLI_DATA << 2;
    size_t n = strlen(text);
    if (n > 160) return;
    memcpy(data + 5, text, n);
    auto packet =
        host.createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, client->shared_secret, data, 5 + n);
#ifdef MESHCORE_ESP32_LORA_OTA
    esp32_lora_ota::bindQueuedReply(packet,text);
#endif
    if (packet) host.sendFloodReply(packet, 300, hashSize);
  }

 public:
  void status(const uint8_t* peer, uint32_t now, char* out, size_t capacity) {
    const auto session = peer ? sessions.find(peer) : nullptr;
    unsigned total, pending, attempts;
    replies.pendingStats(peer,now,total,pending,attempts);
    snprintf(out,capacity,
      "RCLI enabled; peer=%s; sessions=%u/%u; pending=%u/%u; attempts=%u/%u",
      !peer ? "local" : session && session->ready ? "negotiated" : "legacy",
      sessions.readyCount(),unsigned(RCLI_SESSIONS),pending,total,
      attempts,unsigned(MAX_ATTEMPTS));
  }
  size_t login(Host& host, const mesh::Identity& sender, const uint8_t* data, size_t len,
               size_t passwordOffset, uint8_t* response, size_t responseLen) {
    auto client = host.acl.getClient(sender.pub_key, PUB_KEY_SIZE);
    uint32_t nonce;
    if (responseLen != 13 || !client) return responseLen;
    if (client->isAdmin() && trailer(data, len, passwordOffset, nonce)) {
      auto old = sessions.find(sender.pub_key);
      if (!old || old->nonce != nonce) replies.cancel(sender.pub_key);
      sessions.set(sender.pub_key, nonce, true);
      extension(response + 13, nonce);
#ifdef DEBUG
      Serial.println("RCLI login negotiated");
#endif
      return 25;
    }
    sessions.clear(sender.pub_key);
    replies.cancel(sender.pub_key);
    return responseLen;
  }

  bool handle(Host& host, ClientInfo* client, mesh::Packet* packet, uint8_t type,
              const uint8_t* data, size_t len, uint32_t now) {
    if (type != PAYLOAD_TYPE_TXT_MSG || len <= 5) return false;
    uint8_t flags = data[4] >> 2;
    if (flags != TXT_TYPE_CLI_DATA && flags != TXT_TYPE_CLI_COMMAND) return false;
    uint32_t nonce;
    if (!trailer(data, len, 5, nonce)) return false;
    if (!validTextPayload(data, len, 5)) return true;
    // A stale negotiated request must never fall through to the legacy executor.
    if (!client->isAdmin() || !sessions.supports(client->id.pub_key, nonce)) return true;
    const char* command = (const char*)data + 5;
    size_t commandLen = strlen(command);  // trailer() proved the terminator is in bounds
    if (commandLen > MAX_RELIABLE_TEXT) return true;
    uint32_t requestTime = get32(data);
    if (replies.find(client->id.pub_key, nonce, requestTime, command)) return true;
    if (requestTime <= client->last_timestamp) return true;
    auto entry = replies.reserve(now);
    if (!entry) {
      uint32_t stamp = host.getRTCClock()->getCurrentTimeUnique();
      if (stamp == requestTime) stamp = host.getRTCClock()->getCurrentTimeUnique();
      legacyFlood(host, client, stamp, "ERR: RCLI busy; command not executed",
                  packet->getPathHashSize());
      return true;
    }
    memcpy(entry->key, client->id.pub_key, KEY_SIZE);
    entry->nonce = nonce;
    entry->requestTime = requestTime;
    entry->hashSize = packet->getPathHashSize();
    entry->replyFlood = host.routeCache && host.routeCache->enabled && packet->isRouteFlood();
    memcpy(entry->command, command, commandLen + 1);
    client->last_timestamp = requestTime;
    client->last_activity = host.getRTCClock()->getCurrentTime();
    char scratch[161];
    memcpy(scratch, command, commandLen + 1);
#ifdef MESHCORE_ESP32_LORA_OTA
    const bool ota_was_pending=esp32_lora_ota::isPending();
#endif
    host.executeReliableCLI(client, requestTime, scratch, entry->text);
#ifdef MESHCORE_ESP32_LORA_OTA
    if(!ota_was_pending&&esp32_lora_ota::isPending()) {
      if(entry->text[0])esp32_lora_ota::waitForQueuedReply();
      else esp32_lora_ota::waitForReply(nullptr);
    }
#endif
    entry->text[160] = 0;
    entry->replyTime = host.getRTCClock()->getCurrentTimeUnique();
    if (entry->replyTime == requestTime)
      entry->replyTime = host.getRTCClock()->getCurrentTimeUnique();
    if (!entry->text[0]) return true;
    if (strlen(entry->text) > MAX_RELIABLE_TEXT) {
      legacyFlood(host, client, entry->replyTime, entry->text, entry->hashSize);
      return true;
    }
    entry->active = true;
    return true;
  }

  void loop(Host& host, uint32_t now) {
    auto entry = replies.due(now);
    if (!entry) return;
    auto client = host.acl.getClient(entry->key, KEY_SIZE);
    if (!client || !client->isAdmin() || !sessions.supports(entry->key, entry->nonce)) {
      entry->active = false;
      return;
    }
    uint8_t data[167];
    put32(data, entry->replyTime);
    data[4] = (TXT_TYPE_CLI_DATA << 2) | entry->attempts;
    size_t n = strlen(entry->text);
    memcpy(data + 5, entry->text, n + 1);
    extension(data + 6 + n, entry->nonce);
    size_t length = 6 + n + EXT_SIZE;
    auto packet =
        host.createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, client->shared_secret, data, length);
#ifdef HSM_REPEATER
    host.hsmBindReply(entry->text,packet);
#endif
#ifdef MESHCORE_ESP32_LORA_OTA
    esp32_lora_ota::bindQueuedReply(packet,entry->text);
#endif
    entry->lastSend = now;
    if (!packet) {
      entry->wait = 2000;
      return;
    }
    mesh::Utils::sha256((uint8_t*)&entry->acks[entry->attempts], 4, data, length, entry->key,
                        KEY_SIZE);
    entry->ackValid[entry->attempts] = true;
    bool flood = entry->replyFlood || entry->attempts != 0 || client->out_path_len == 0xFF;
    entry->wait = flood ? RCLI_FLOOD_ACK_MS : timeout(client->out_path_len);
    if (!flood && host.routeCache)
      host.routeCache->track(*client, mesh::RouteCache::SERVER_ACK, entry->acks[0], now, entry->wait);
    ++entry->attempts;
#ifdef DEBUG
    Serial.print("RCLI reply request=");
    Serial.print((unsigned long)entry->requestTime);
    Serial.print(" attempt=");
    Serial.print((unsigned)entry->attempts);
    Serial.print(" route=");
    Serial.println(flood ? "flood" : "direct");
#endif
    if (flood)
      host.sendFloodReply(packet, 300, entry->hashSize);
    else
      host.sendDirect(packet, client->out_path, client->out_path_len, 300);
  }

  bool ack(uint32_t value) {
    bool matched = replies.ack(value);
#ifdef DEBUG
    if (matched) Serial.println("RCLI reply acknowledged");
#endif
    return matched;
  }
};
}  // namespace rcli
#endif
