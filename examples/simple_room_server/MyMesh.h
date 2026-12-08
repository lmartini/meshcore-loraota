#pragma once
#include "RoomEnvironment.h"

#include <Arduino.h> // needed for PlatformIO
#include <Mesh.h>
#ifdef RCLI
#include <helpers/ReliableCLIServer.h>
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  #include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
#include <LittleFS.h>
#elif defined(ESP32)
#include <SPIFFS.h>
#endif

#include <helpers/ArduinoHelpers.h>
#include <helpers/StaticPoolPacketManager.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/IdentityStore.h>
#include <helpers/AdvertDataHelpers.h>
#include <helpers/TxtDataHelpers.h>
#include <helpers/CommonCLI.h>
#include <helpers/StatsFormatHelper.h>
#include <helpers/ClientACL.h>
#include <helpers/ReplyEchoGuard.h>
#include <helpers/RegionMap.h>
#include <helpers/RoutingPolicy.h>
#include <RTClib.h>
#include <target.h>

/* ------------------------------ Config -------------------------------- */

#ifndef FIRMWARE_BUILD_DATE
#define FIRMWARE_BUILD_DATE __DATE__
#endif

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "v1.19.0-env-r2.1"
#endif

#ifndef LORA_FREQ
#define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
#define LORA_BW 250
#endif
#ifndef LORA_SF
#define LORA_SF 10
#endif
#ifndef LORA_CR
#define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
#define LORA_TX_POWER 20
#endif

#ifndef ADVERT_NAME
#define ADVERT_NAME "Test BBS"
#endif
#ifndef ADVERT_LAT
#define ADVERT_LAT 0.0
#endif
#ifndef ADVERT_LON
#define ADVERT_LON 0.0
#endif

#ifndef ADMIN_PASSWORD
#define ADMIN_PASSWORD "password"
#endif

#ifndef MAX_UNSYNCED_POSTS
#define MAX_UNSYNCED_POSTS 32
#endif

#ifndef SERVER_RESPONSE_DELAY
#define SERVER_RESPONSE_DELAY 300
#endif

#ifndef TXT_ACK_DELAY
#define TXT_ACK_DELAY 200
#endif

#define FIRMWARE_ROLE "room_server"

#define PACKET_LOG_FILE "/packet_log"

#define MAX_POST_TEXT_LEN (160 - 9)

struct PostInfo {
  mesh::Identity author;
  uint32_t post_timestamp; // by OUR clock
  char text[MAX_POST_TEXT_LEN + 1];
};

class MyMesh : public mesh::Mesh, public CommonCLICallbacks {
#ifdef RCLI
  friend class rcli::Server<MyMesh>;
  rcli::Server<MyMesh> _rcli;
  void executeReliableCLI(ClientInfo* client, uint32_t timestamp, char* command, char* reply) {
    (void)client; handleCommand(timestamp, command, reply);
  }
#endif

  FILESYSTEM *_fs;
  bool _loginEnvironmentEnabled = true;
  void loadLoginEnvironmentSetting();
  bool saveLoginEnvironmentSetting(bool enabled);
  uint32_t last_millis;
  uint64_t uptime_millis;
  unsigned long next_local_advert, next_flood_advert;
  bool _logging;
  bool region_load_active;
  NodePrefs _prefs;
  TransportKeyStore key_store;
  RegionMap region_map, temp_map;
  ClientACL acl;
  ReplyEchoGuard _reply_echo;
  CommonCLI _cli;
  unsigned long dirty_contacts_expiry;
  uint8_t reply_data[MAX_PACKET_PAYLOAD];
  unsigned long next_push;
  uint16_t _num_posted, _num_post_pushes;
  int next_client_idx; // for round-robin polling
  int next_post_idx;
  PostInfo posts[MAX_UNSYNCED_POSTS]; // cyclic queue
  CayenneLPP telemetry;
  RegionEntry *load_stack[8];
  RegionEntry *recv_pkt_region;
  TransportKey default_scope;
  unsigned long set_radio_at, revert_radio_at;
  float pending_freq;
  float pending_bw;
  uint8_t pending_sf;
  uint8_t pending_cr;
  int matching_peer_indexes[MAX_CLIENTS];

  void addPost(ClientInfo *client, const char *postData);
  void storePost(const mesh::Identity &author, const char *postData);
  void pushPostToClient(ClientInfo *client, PostInfo &post);
  uint8_t getUnsyncedCount(ClientInfo *client);
  bool processAck(const uint8_t *data);
  mesh::Packet *createSelfAdvert();
  File openAppend(const char *fname);
  int handleRequest(ClientInfo *sender, uint32_t sender_timestamp, uint8_t *payload,
                    size_t payload_len);

protected:
  float getAirtimeBudgetFactor() const override { return _prefs.airtime_factor; }

  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;
  void logRx(mesh::Packet *pkt, int len, float score) override;
  void logTx(mesh::Packet *pkt, int len) override;
  void logTxFail(mesh::Packet *pkt, int len) override;

  int calcRxDelay(float score, uint32_t air_time) const override;
  const char *getLogDateTime() override;
  uint32_t getRetransmitDelay(const mesh::Packet *packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet *packet) override;

  int getInterferenceThreshold() const override { return _prefs.interference_threshold; }
  bool getCADEnabled() const override { return _prefs.cad_enabled; }
  int getAGCResetInterval() const override {
    return ((int)_prefs.agc_reset_interval) * 4000; // milliseconds
  }
  uint8_t getExtraAckTransmitCount() const override { return _prefs.multi_acks; }

  mesh::DispatcherAction onRecvPacket(mesh::Packet *pkt) override;

  bool allowPacketForward(const mesh::Packet *packet) override;
  void onAnonDataRecv(mesh::Packet *packet, const uint8_t *secret, const mesh::Identity &sender,
                      uint8_t *data, size_t len) override;
  int searchPeersByHash(const uint8_t *hash) override;
  void getPeerSharedSecret(uint8_t *dest_secret, int peer_idx) override;
  void onPeerDataRecv(mesh::Packet *packet, uint8_t type, int sender_idx, const uint8_t *secret,
                      uint8_t *data, size_t len) override;
  bool onPeerPathRecv(mesh::Packet *packet, int sender_idx, const uint8_t *secret, uint8_t *path,
                      uint8_t path_len, uint8_t extra_type, uint8_t *extra,
                      uint8_t extra_len) override;
  void onAckRecv(mesh::Packet *packet, uint32_t ack_crc) override;

#if ENV_INCLUDE_GPS == 1
  void applyGpsPrefs() {
    if (sensors.getSettingByKey("gps_interval") != nullptr) {
      // gps_interval was introduced only for EnvironmentSensorManager
      // and has little interest ... kept only as a legacy
      char interval[11];
      snprintf(interval, sizeof(interval), "%lu", (unsigned long)_prefs.gps_interval);
      sensors.setSettingValue("gps_interval", interval);
    }
    _prefs.getGpsPrefs()->apply(sensors);
  }
#endif

  void sendFloodReply(mesh::Packet *packet, unsigned long delay_millis, uint8_t path_hash_size);

public:
  MyMesh(mesh::MainBoard &board, mesh::Radio &radio, mesh::MillisecondClock &ms, mesh::RNG &rng,
         mesh::RTCClock &rtc, mesh::MeshTables &tables);

  struct DisplayNameEntry {
    uint8_t key[PUB_KEY_SIZE];
    char name[32];
    bool used;
  };
  struct CliReplyCacheEntry {
    bool valid = false;
    uint8_t key[PUB_KEY_SIZE];
    uint32_t requestTime;
    uint32_t savedAt;
    uint32_t lastRetryAt;
    uint8_t textType;
    char command[161];
    char response[161];
  };

  CliReplyCacheEntry cliReplyCache[8];
  unsigned cliReplyCacheNext = 0;

  CliReplyCacheEntry *cacheCliRequest(ClientInfo *client, uint32_t timestamp, uint8_t textType,
                                      const char *command);

  bool resendCachedCli(ClientInfo *client, uint32_t timestamp, uint8_t textType,
                       const uint8_t *command, size_t available, uint8_t pathHashSize);

  RoomEnvironment roomEnvironment;
  void updateEnvironment() { roomEnvironment.update(sensors, millis()); }
  void formatEnvironment(char *output, size_t size, bool compact = true) const {
    roomEnvironment.format(output, size, compact);
  }
  bool displayNamesDirty = false;
  uint32_t displayNamesDirtySince = 0;

  void loadDisplayNames();
  bool saveDisplayNames();
  void serviceDisplayNames();

  void markDisplayNamesDirty() {
    // Start the timer only on the first unsaved change.
    if (!displayNamesDirty) {
      displayNamesDirtySince = millis();
    }
    displayNamesDirty = true;
  }


  void sendLoginEnvironment(ClientInfo *client, uint8_t pathHashSize);

  DisplayNameEntry displayNames[64] = {};
  unsigned displayNameNext = 0;

  void onAdvertRecv(mesh::Packet *packet, const mesh::Identity &id, uint32_t timestamp,
                    const uint8_t *app_data, size_t app_data_len) override {
    (void)packet;
    (void)timestamp;

    if (!app_data || app_data_len == 0 || app_data_len > MAX_ADVERT_DATA_SIZE) {
      return;
    }

    AdvertDataParser advert(app_data, (uint8_t)app_data_len);
    if (!advert.isValid() || !advert.hasName())
      return;

    char name[32];
    snprintf(name, sizeof(name), "%s", advert.getName());

    for (char *p = name; *p; ++p) {
      if ((unsigned char)*p < 32)
        *p = ' ';
    }

    int slot = -1;

    for (int i = 0; i < 64; ++i) {
      if (displayNames[i].used && memcmp(displayNames[i].key, id.pub_key, PUB_KEY_SIZE) == 0) {
        slot = i;
        break;
      }
    }

    if (slot >= 0 && strcmp(displayNames[slot].name, name) == 0) {
      return; // Already stored; no flash write needed.
    }

    if (slot < 0) {
      slot = displayNameNext;
      displayNameNext = (displayNameNext + 1) % 64;
    }

    DisplayNameEntry &entry = displayNames[slot];
    memcpy(entry.key, id.pub_key, PUB_KEY_SIZE);

    memset(entry.name, 0, sizeof(entry.name));
    snprintf(entry.name, sizeof(entry.name), "%s", name);
    entry.used = true;

    markDisplayNamesDirty();
  }

  const char *getDisplaySenderName(const PostInfo &post) {
    if (post.author.matches(self_id)) {
      return _prefs.node_name;
    }

    for (int i = 0; i < 64; ++i) {
      if (displayNames[i].used &&
          memcmp(displayNames[i].key, post.author.pub_key, PUB_KEY_SIZE) == 0) {
        return displayNames[i].name;
      }
    }

    return "Unknown";
  }

  // Read-only UI access. Age 0 is the newest retained post.
  const PostInfo *getDisplayPost(int age) const {
    if (age < 0 || age >= MAX_UNSYNCED_POSTS)
      return nullptr;

    int index = (next_post_idx + MAX_UNSYNCED_POSTS - 1 - age) % MAX_UNSYNCED_POSTS;

    return posts[index].post_timestamp ? &posts[index] : nullptr;
  }

  int getDisplayPostCount() const {
    int count = 0;
    while (count < MAX_UNSYNCED_POSTS && getDisplayPost(count)) {
      ++count;
    }
    return count;
  }
  void begin(FILESYSTEM *fs);
  void addSystemPost(const char *postData);

  const char *getFirmwareVer() override { return FIRMWARE_VERSION; }
  const char *getBuildDate() override { return FIRMWARE_BUILD_DATE; }
  const char *getRole() override { return FIRMWARE_ROLE; }
  const char *getNodeName() { return _prefs.node_name; }
  NodePrefs *getNodePrefs() { return &_prefs; }

  void savePrefs() override { _cli.savePrefs(_fs); }

  void sendFloodScoped(const TransportKey &scope, mesh::Packet *pkt, uint32_t delay_millis,
                       uint8_t path_hash_size);

  // CommonCLICallbacks
  void applyTempRadioParams(float freq, float bw, uint8_t sf, uint8_t cr,
                            int timeout_mins) override;
  bool formatFileSystem() override;
  void sendSelfAdvertisement(int delay_millis, bool flood) override;
  void updateAdvertTimer() override;
  void updateFloodAdvertTimer() override;

  void setLoggingOn(bool enable) override { _logging = enable; }

  void eraseLogFile() override { _fs->remove(PACKET_LOG_FILE); }

  void dumpLogFile() override;
  void setTxPower(int8_t power_dbm) override;
  bool setRxBoostedGain(bool enable) override;

  void formatNeighborsReply(char *reply) override { strcpy(reply, "not supported"); }
  void formatStatsReply(char *reply) override;
  void formatRadioStatsReply(char *reply) override;
  void formatPacketStatsReply(char *reply) override;
  void startRegionsLoad() override;
  bool saveRegions() override;
  void onDefaultRegionChanged(const RegionEntry *r) override;

  mesh::LocalIdentity &getSelfId() override { return self_id; }

  static bool saveFilter(ClientInfo *client);

  void saveIdentity(const mesh::LocalIdentity &new_id) override;
  void clearStats() override;
  void handleCommand(uint32_t sender_timestamp, char *command, char *reply);
  void loop();
};
