// SPDX-License-Identifier: MIT
#if defined(MESHCORE_ESP32_LORA_OTA)
#if !defined(ESP32) || (!defined(LOTA_S3_PROFILE) && !defined(SEEED_XIAO_S3) && !defined(E290_REPEATER))
#error MESHCORE_ESP32_LORA_OTA requires an enabled ESP32-S3 receiver profile
#endif
#include "LoraOTA.h"
#include "lora_ota/Receiver.h"
#include "lora_ota/SessionRecord.h"
#include "../nrf52/LoraOTAParser.h" // shared fixed-point command parser; no nRF APIs
#include "../../../examples/simple_sensor/lora_sender/Protocol.h"
#include <Arduino.h>
#include <target.h>
#include <Packet.h>
#include <Preferences.h>
#include <WiFi.h>
#ifdef WITH_ESPNOW_BRIDGE
#include <esp_now.h>
#endif
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <bootloader_random.h>

#ifdef E290_REPEATER
#include "../../../examples/companion_radio/E290BatteryProtection.h"
#ifdef HELTEC_E290_2W
static constexpr uint32_t OTA_TARGET_ID=lora_sender::E290_2W_BOARD;
static constexpr int8_t OTA_DRIVE=8; // SX1262 input to E22 PA
#else
static constexpr uint32_t OTA_TARGET_ID=lora_sender::E290_BOARD;
static constexpr int8_t OTA_DRIVE=22;
#endif
#elif defined(LOTA_S3_PROFILE)
using ReceiverProfile = lora_sender::s3::LOTA_S3_PROFILE;
static constexpr uint32_t OTA_TARGET_ID=ReceiverProfile::Board;
static constexpr int8_t OTA_DRIVE=ReceiverProfile::Drive;
static_assert(OTA_DRIVE==LORA_TX_POWER, "Review the LoRaOTA radio drive for this board");
#else
static constexpr uint32_t OTA_TARGET_ID=lora_sender::XIAO_S3_BOARD;
static constexpr int8_t OTA_DRIVE=22;
#endif
extern RADIO_CLASS radio;
static esp_timer_handle_t trial_timer=nullptr;
static void trialExpired(void*) { esp_restart(); }
// Arduino normally confirms an OTA image BEFORE setup. Defer that confirmation
// until MeshCore has initialized successfully, with a bounded trial boot.
extern "C" bool verifyRollbackLater() {
  const auto* running=esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if(running&&esp_ota_get_state_partition(running,&state)==ESP_OK&&state==ESP_OTA_IMG_PENDING_VERIFY) {
    esp_timer_create_args_t args{};args.callback=trialExpired;args.name="ota_trial";
    if(esp_timer_create(&args,&trial_timer)!=ESP_OK ||
       esp_timer_start_once(trial_timer,60000000ULL)!=ESP_OK)esp_restart();
  }
  return true;
}
// Retained explicitly by --undefined. Read-only data, aligned like nRF markers.
extern "C" {
struct S3Marker { char magic[16]; uint32_t abi,board,start,reserved; };
#if defined(LOTA_S3_PROFILE) || (defined(E290_REPEATER) && defined(WITH_ESPNOW_BRIDGE))
extern const S3Marker esp32_s3_lora_ota_marker
#elif defined(E290_REPEATER)
extern const S3Marker e290_lora_ota_marker
#else
extern const S3Marker xiao_s3_lora_ota_marker
#endif
  __attribute__((used,aligned(4))) = {
    LOTA_APP_MARKER,1,OTA_TARGET_ID,lora_sender::ESP32_APP_START,0
  };
}

namespace esp32_lora_ota {
static SessionRecord record{};
static Preferences nv;
static bool nv_ready=false,pending=false,waiting_reply=false,tx_active=false,active=false;
static uint32_t requested_at=0;
static const mesh::Packet* reply_packet=nullptr;
static uint8_t reply_hash[MAX_HASH_SIZE];
static char scheduled_reply[128];
static constexpr uint32_t REPLY_WAIT_MS=120000;
static lota_receiver_t receiver;
static esp_ota_handle_t update_handle=0;
static bool update_open=false;
static const esp_partition_t* destination=nullptr;

static bool openNV() {
  if(!nv_ready)nv_ready=nv.begin("lora_rx",false);
  return nv_ready;
}
static bool saveRecord() {
  record.crc=recordCRC(record);
  SessionRecord check{};
  return openNV() && nv.putBytes("session",&record,sizeof(record))==sizeof(record) &&
    nv.getBytes("session",&check,sizeof(check))==sizeof(check) &&
    !memcmp(&record,&check,sizeof(record));
}
static bool clearRecord() {
  return openNV() && (!nv.isKey("session") ||
    (nv.remove("session") && !nv.isKey("session")));
}
bool installed() {
  const auto* running=esp_ota_get_running_partition();
  const auto* a=esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_0,nullptr);
  const auto* b=esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_1,nullptr);
  const auto* data=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_OTA,nullptr);
  return ESP.getFlashChipSize()>=FLASH_BYTES && running && a && b && data &&
    a->address==0x10000 && b->address==SECOND_SLOT &&
    a->size==SLOT_BYTES && b->size==SLOT_BYTES &&
    data->address==0xe000 && data->size==0x2000 &&
    (running->address==a->address || running->address==b->address);
}
bool isPending(){return pending;}
static void cancelPending() {
  pending=waiting_reply=false;reply_packet=nullptr;
  board.setInhibitSleep(WiFi.getMode()!=WIFI_OFF);
  memset(&record,0,sizeof(record));
}
void waitForReply(const mesh::Packet* packet) {
  if(!pending)return;
  if(!packet){cancelPending();return;}
  reply_packet=packet;packet->calculatePacketHash(reply_hash);
  waiting_reply=true;requested_at=millis();
}
void waitForQueuedReply() {
  if(!pending)return;
  waiting_reply=true;reply_packet=nullptr;requested_at=millis();
}
void bindQueuedReply(const mesh::Packet* packet,const char* text) {
  if(!pending||!waiting_reply||reply_packet||!packet)return;
  if(strlen(text)>3&&text[2]=='|')text+=3;
  if(strcmp(text,scheduled_reply))return;
  // Keep the original queue deadline; allocation retries cannot extend it.
  reply_packet=packet;packet->calculatePacketHash(reply_hash);
}
void replyTxComplete(const mesh::Packet* packet,bool success) {
  if(!pending||!waiting_reply||packet!=reply_packet)return;
  uint8_t hash[MAX_HASH_SIZE];packet->calculatePacketHash(hash);
  if(memcmp(hash,reply_hash,sizeof(hash)))return;
  if(!success||uint32_t(millis()-requested_at)>=REPLY_WAIT_MS){cancelPending();return;}
  waiting_reply=false;reply_packet=nullptr;requested_at=millis();
}
void transmitting(bool value){tx_active=value;}
bool handleCommand(const char* command,char* reply) {
  if(!strcmp(command,"loraota status")) {
    snprintf(reply,128,"LoRa OTA S3: slots=%s pending=%u receiver=%u recovery=%lu bytes=%lu/%lu",
      installed()?"ok":"invalid",pending,active,(unsigned long)record.recovery,
      (unsigned long)receiver.next,(unsigned long)receiver.manifest.size);return true;
  }
  if(!strcmp(command,"cancel loraota")) {
    if(active){strcpy(reply,"Error: receiver already active");return true;}
    cancelPending();strcpy(reply,"OK LoRa OTA schedule cancelled");return true;
  }
  if(strncmp(command,"start loraota",13))return false;
  uint32_t frequency,seconds;
  if(!lota_parse_command(command,&frequency,&seconds)) {
    strcpy(reply,"Error: start loraota <863..928 MHz> <10..3600 seconds>");return true;
  }
  if(!installed()){strcpy(reply,"Error: incompatible S3 LoRa OTA partition layout");return true;}
  if(pending||active){strcpy(reply,"Error: LoRa OTA already scheduled");return true;}
  if(!openNV()){strcpy(reply,"Error: cannot open session storage");return true;}
  memset(&record,0,sizeof(record));record.magic=0x31523353u;
  record.origin=esp_ota_get_running_partition()->address;
  record.frequency=frequency;record.seconds=seconds;
  // RF supplies entropy when WiFi is running. Otherwise temporarily enable
  // Espressif's SAR entropy source (disable again before ADC/sensor use).
  const bool entropy=WiFi.getMode()==WIFI_OFF;
  if(entropy)bootloader_random_enable();
  esp_fill_random(record.key,sizeof(record.key));
  if(entropy)bootloader_random_disable();
  record.crc=recordCRC(record);
  if(!validRecord(record)){strcpy(reply,"Error: session key generation failed");return true;}
  char key[33];const char* hex="0123456789abcdef";
  for(unsigned i=0;i<16;++i){key[2*i]=hex[record.key[i]>>4];key[2*i+1]=hex[record.key[i]&15];}key[32]=0;
  snprintf(reply,128,"OK loraota %lu.%06lu %lus; starts in 10s; key=%s",
    (unsigned long)(frequency/1000000),(unsigned long)(frequency%1000000),(unsigned long)seconds,key);
  strcpy(scheduled_reply,reply);
  pending=true;requested_at=millis();board.setInhibitSleep(true);return true;
}

// All writes target the INACTIVE app partition. Persist recovery before erase.
static bool storageBegin(void*,const lota_manifest_t* m) {
  if(update_open){esp_ota_abort(update_handle);update_open=false;}
  destination=esp_ota_get_next_update_partition(nullptr);
  const auto* running=esp_ota_get_running_partition();
  if(!installed()||!destination||!running||destination->address==running->address||
     m->size>destination->size)return false;
  record.recovery=1;
  if(!saveRecord())return false;
  // Incremental sector erase avoids a multi-second full-slot erase before ACK.
  update_open=esp_ota_begin(destination,OTA_WITH_SEQUENTIAL_WRITES,&update_handle)==ESP_OK;
  return update_open;
}
static bool storageWrite(void*,uint32_t,const uint8_t* bytes,size_t n) {
  return update_open && esp_ota_write(update_handle,bytes,n)==ESP_OK;
}
static bool storageMatches(void*,uint32_t offset,const uint8_t* bytes,size_t n) {
  uint8_t check[LOTA_CHUNK];
  return destination && n<=sizeof(check) && offset<=destination->size && n<=destination->size-offset &&
    esp_partition_read(destination,offset,check,n)==ESP_OK && !memcmp(bytes,check,n);
}
class FlashImage:public lora_sender::ImageReader {
  uint32_t bytes_;
public:
  explicit FlashImage(uint32_t bytes):bytes_(bytes){}
  uint32_t size()const override{return bytes_;}
  bool read(uint32_t offset,uint8_t* data,size_t n)override {
    if(offset>bytes_||n>bytes_-offset)return false;
    bool ok=esp_partition_read(destination,offset,data,n)==ESP_OK;delay(0);return ok;
  }
};
static bool storageFinish(void*,const lota_manifest_t* m) {
  if(!update_open)return false;
  const esp_err_t result=esp_ota_end(update_handle);update_open=false;
  if(result!=ESP_OK)return false; // ESP chip/image/checksum validation
  FlashImage image(m->size);lora_sender::ImageInfo info{};const char* error;
  if(!lora_sender::inspectImage(image,info,error)||info.board!=m->board||
     memcmp(info.sha,m->sha256,sizeof(info.sha)))return false;
  // NVS session is retained until the NEW app has completed setup. If power
  // fails before this selection, the intact old app re-enters recovery.
  return esp_ota_set_boot_partition(destination)==ESP_OK;
}

// Match CustomSX1262::std_init defaults on boards with no explicit TCXO override.
#ifdef SX126X_DIO3_TCXO_VOLTAGE
static constexpr float otaTcxo = SX126X_DIO3_TCXO_VOLTAGE;
#else
static constexpr float otaTcxo = 1.6f;
#endif
static bool configureRadio(bool fsk,uint8_t sf=7,uint8_t bw=5,uint8_t cr=1,
                           uint32_t br=300000,uint32_t dev=75000,uint8_t fbw=0x09,uint8_t shape=0x09) {
  radio.clearDio1Action();
#if defined(SX126X_RXEN) && defined(SX126X_TXEN)
  radio.setRfSwitchPins(SX126X_RXEN,SX126X_TXEN);
#endif
  int16_t result;
  if(fsk) {
    if(!lota_fsk_valid(br,dev,fbw,shape))return false;
    result=radio.beginFSK(record.frequency/1000000.0f,br/1000.0f,dev/1000.0f,
      lota_fsk_bw(fbw)/1000.0f,OTA_DRIVE,256,otaTcxo,false);
    if(result!=RADIOLIB_ERR_NONE)return false;
    uint8_t sync[]={0x4d,0x43,0x4f,0x54};
    uint8_t shaping=shape==0?RADIOLIB_SHAPING_NONE:shape==8?RADIOLIB_SHAPING_0_3:
      shape==9?RADIOLIB_SHAPING_0_5:shape==10?RADIOLIB_SHAPING_0_7:RADIOLIB_SHAPING_1_0;
    if(radio.setDataShaping(shaping)!=0||radio.setSyncWord(sync,4)!=0||
       radio.variablePacketLengthMode(255)!=0||radio.setCRC(2,0xffff,0x1021,false)!=0||
       radio.setWhitening(true,0x01ff)!=0)return false;
  } else {
    if(!lota_link_valid(sf,bw,cr))return false;
    result=radio.begin(record.frequency/1000000.0f,lota_bw(bw)/1000.0f,sf,cr+4,
      0x12,OTA_DRIVE,12,otaTcxo,false);
    if(result!=RADIOLIB_ERR_NONE||radio.setCRC(2)!=0||radio.explicitHeader()!=0||
       radio.invertIQ(false)!=0||radio.forceLDRO(lota_symbol_us(sf,bw)>=16000)!=0)return false;
  }
#ifdef SX126X_DIO2_AS_RF_SWITCH
  if(radio.setDio2AsRfSwitch(SX126X_DIO2_AS_RF_SWITCH)!=0)return false;
#endif
#ifdef SX126X_REGISTER_PATCH
  // Reapply the Heltec RX fix after each LoRa / GFSK reinitialization.
  uint8_t value=0;
  radio.readRegister(0x8B5,&value,1);
  value|=1;
  radio.writeRegister(0x8B5,&value,1);
#endif
  return radio.setCurrentLimit(SX126X_CURRENT_LIMIT)==0 && radio.setRxBoostedGainMode(true)==0 &&
    radio.SX1262::startReceive()==0;
}
static bool send(const uint8_t* bytes,size_t n,uint32_t timeout) {
  if(radio.standby()!=0)return false;
  board.onBeforeTransmit();
  if(radio.startTransmit(bytes,n)!=0){board.onAfterTransmit();return false;}
  const uint32_t started=millis();
  while(!digitalRead(P_LORA_DIO_1)) {
    if(uint32_t(millis()-started)>=timeout){radio.finishTransmit();board.onAfterTransmit();return false;}
    delayMicroseconds(20);
    // Give FreeRTOS time on very slow arbitrary profiles, without delaying the
    // fast GFSK TX/RX turnaround for the normal 300 kbit/s setting.
    if(uint32_t(millis()-started)>20)delay(1);
  }
  const bool ok=radio.finishTransmit()==0;
  board.onAfterTransmit();
  return radio.SX1262::startReceive()==0 && ok;
}
static int receive(uint8_t* bytes,size_t cap) {
  if(!digitalRead(P_LORA_DIO_1))return 0;
  const size_t n=radio.getPacketLength();
  const bool ok=n>0 && n<=cap && radio.readData(bytes,n)==0;
  if(!ok)radio.standby();
  if(radio.SX1262::startReceive()!=0)return -1;
  return ok?int(n):0;
}
static bool usbCommand() {
  static char line[80];static size_t used=0;static bool overflow=false;
  while(Serial.available()) {
    const char c=Serial.read();
    if(c=='\n'||c=='\r') {
      if(overflow){Serial.println("Error: command too long");overflow=false;used=0;continue;}
      if(!used)continue;
      line[used]=0;used=0;
      if(!strcmp(line,"cancel loraota")) {
        if(receiver.done){Serial.println("Update committed; rebooting shortly");continue;}
        if(!clearRecord()){Serial.println("Error: session clear failed");continue;}
        Serial.println("Cancelled; rebooting intact previous app");Serial.flush();return true;
      }
      if(!strcmp(line,"reboot")){Serial.flush();ESP.restart();}
      if(!strcmp(line,"loraota status")||!strcmp(line,"status")) {
        Serial.printf("LoRa OTA S3: freq=%lu recovery=%lu bytes=%lu/%lu done=%u failed=%u\n",
          (unsigned long)record.frequency,(unsigned long)record.recovery,
          (unsigned long)receiver.next,(unsigned long)receiver.manifest.size,receiver.done,receiver.failed);
      }else Serial.println("Use: loraota status, cancel loraota, reboot");
    }else if(used+1<sizeof(line)&&!overflow)line[used++]=c;
    else overflow=true;
  }
  return false;
}
static void runReceiver() {
  pending=false;active=true;board.setInhibitSleep(true);
#ifdef WITH_ESPNOW_BRIDGE
  // Stop callbacks before shutting down Wi-Fi. All receiver exits reboot,
  // so normal startup restores the configured bridge, including on timeout.
  esp_now_deinit();
#endif
  WiFi.mode(WIFI_OFF);
  lota_storage_t storage{storageBegin,storageWrite,storageMatches,storageFinish};
  lota_receiver_init(&receiver,OTA_TARGET_ID,record.key,storage,nullptr);
  bool ready=configureRadio(false),custom=false,completed=false;
  uint32_t entered=millis(),last_activity=entered,last_beacon=entered,completed_at=0;
  uint32_t link_timeout=10000,retry_at=entered;
  uint8_t beacon[40],packet[LOTA_FRAME_MAX],response[LOTA_FRAME_MAX];
  lota_discovery(record.key,OTA_TARGET_ID,record.frequency,record.recovery,beacon);
  const uint32_t beacon_interval=2000+lota_get32(beacon+12)%1000;
  Serial.println("LoRa OTA S3 receiver active");
  for(;;) {
    delay(1);const uint32_t now=millis();
#ifdef E290_REPEATER
    e290_battery::poll();
#endif
    if(usbCommand())break;
    if(!receiver.started&&!record.recovery&&uint32_t(now-entered)>=record.seconds*1000) {
      if(clearRecord())break; // do not forget a session if NVS fails
    }
    if(completed&&uint32_t(now-completed_at)>=lota_completion_wait_ms(link_timeout))break;
    if(custom&&!receiver.done&&uint32_t(now-last_activity)>=link_timeout) {
      ready=configureRadio(false);custom=false;
      receiver.fsk=false;receiver.sf=7;receiver.bw=5;receiver.cr=1;link_timeout=10000;
      retry_at=now;
    }
    if(!ready) {
      if(uint32_t(now-retry_at)>=2000){ready=configureRadio(false);custom=false;link_timeout=10000;retry_at=now;}
      continue;
    }
    const bool advertise=!custom&&!receiver.done&&
      (!receiver.have_manifest||uint32_t(now-last_activity)>=10000);
    if(advertise&&uint32_t(now-last_beacon)>=beacon_interval) {
      lota_discovery(record.key,OTA_TARGET_ID,record.frequency,
        receiver.started||record.recovery,beacon);
      ready=send(beacon,sizeof(beacon),2000);last_beacon=millis();
      if(!ready){retry_at=millis();continue;}
    }
    const int n=receive(packet,sizeof(packet));
    if(n<0){ready=false;retry_at=now;continue;}
    if(!n)continue;
    const size_t count=lota_receive(&receiver,packet,size_t(n),response);
    if(count&&response[12]<=LOTA_DONE)last_activity=millis();
    if(count)ready=send(response,count,link_timeout);
    if(receiver.config_pending) {
      receiver.config_pending=false;delay(250); // old modulation ACK first
      ready=configureRadio(receiver.fsk,receiver.sf,receiver.bw,receiver.cr,
        receiver.fsk_br,receiver.fsk_dev,receiver.fsk_bw,receiver.fsk_shape);
      custom=receiver.fsk||receiver.sf!=7||receiver.bw!=5||receiver.cr!=1;
      link_timeout=lota_link_idle_ms(receiver.sf,receiver.bw,receiver.cr,receiver.fsk,receiver.fsk_br);
      last_activity=millis();
    }
    if(!ready)retry_at=millis();
    if(receiver.done&&!completed){completed=true;completed_at=millis();Serial.println("Image verified and committed; final ACK grace 30s");}
  }
  radio.standby();
  if(update_open){esp_ota_abort(update_handle);update_open=false;}
  Serial.flush();ESP.restart(); // restores MeshCore's radio settings cleanly
}
void bootRecovery() {
  if(!openNV()||nv.getBytesLength("session")!=sizeof(record))return;
  SessionRecord saved{};nv.getBytes("session",&saved,sizeof(saved));
  if(!validRecord(saved)){Serial.println("LoRa OTA: invalid saved session; booting intact app");return;}
  const auto* running=esp_ota_get_running_partition();
  if(!installed()||!running)return;
  if(running->address!=saved.origin)return; // new app; clear after setup completes
  record=saved;
  // Initialize the board's SPI bus before taking direct ownership of SX1262.
  // A failed initialization is retried by runReceiver; USB remains responsive.
  radio_init();runReceiver();
}
void bootComplete() {
  // This call only confirms rollback if the installed bootloader supports it.
  esp_ota_img_states_t state;
  const auto* running=esp_ota_get_running_partition();
  if(running&&esp_ota_get_state_partition(running,&state)==ESP_OK&&state==ESP_OTA_IMG_PENDING_VERIFY) {
    if(esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK)return;
  }
  if(trial_timer){esp_timer_stop(trial_timer);esp_timer_delete(trial_timer);trial_timer=nullptr;}
  SessionRecord saved{};
  if(openNV()&&nv.getBytes("session",&saved,sizeof(saved))==sizeof(saved)&&
     validRecord(saved)&&running&&running->address!=saved.origin)clearRecord();
}
void loop() {
  if(pending&&waiting_reply) {
    if(uint32_t(millis()-requested_at)>=REPLY_WAIT_MS)cancelPending();
    return;
  }
  if(!pending||tx_active||uint32_t(millis()-requested_at)<10000)return;
  if(!saveRecord()){Serial.println("LoRa OTA: session save failed; remaining in MeshCore");cancelPending();return;}
  runReceiver();
}
}
#endif
