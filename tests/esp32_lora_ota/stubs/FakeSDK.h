#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <vector>
#include <string>
#include <map>
#include <stdexcept>
struct Restart {};
extern uint32_t fake_clock;
inline uint32_t millis(){return fake_clock;}
inline void delay(unsigned n){fake_clock+=n;}
inline void delayMicroseconds(unsigned n){fake_clock+=n/1000;}
static bool irq_ready=true;
inline int digitalRead(int){if(!irq_ready)++fake_clock;return irq_ready;}
struct SerialMock {
  std::string input;
  int available(){return input.size();}
  int read(){char c=input[0];input.erase(0,1);return c;}
  void println(const char*){}
  void printf(const char*,...){}
  void flush(){}
};
extern SerialMock Serial;
struct ESPMock {
#if defined(E290_REPEATER) || defined(TEST_16MB)
  uint32_t getFlashChipSize(){return 0x1000000;}
#else
  uint32_t getFlashChipSize(){return 0x800000;}
#endif
  void restart(){throw Restart();}
};
extern ESPMock ESP;
inline void esp_restart(){throw Restart();}
inline void esp_fill_random(void* p,size_t n){memset(p,0x13,n);}
inline void bootloader_random_enable(){}
inline void bootloader_random_disable(){}
constexpr int WIFI_OFF=0;
struct WiFiMock {int current=0;int getMode(){return current;}void mode(int m){current=m;}};
extern WiFiMock WiFi;
extern std::map<std::string,std::vector<uint8_t>> fake_nv;
extern bool nv_writes_ok;
class Preferences {
public:
  bool begin(const char*,bool){return true;}
  bool isKey(const char* key){return fake_nv.count(key);}
  bool remove(const char* key){if(!nv_writes_ok)return false;return fake_nv.erase(key);}
  size_t getBytesLength(const char* key){return fake_nv[key].size();}
  size_t putBytes(const char* key,const void* p,size_t n){if(!nv_writes_ok)return 0;auto b=(const uint8_t*)p;fake_nv[key].assign(b,b+n);return n;}
  size_t getBytes(const char* key,void* p,size_t n){auto& v=fake_nv[key];if(v.size()>n)return 0;memcpy(p,v.data(),v.size());return v.size();}
};
constexpr unsigned MAX_HASH_SIZE=8;
namespace mesh {
class Packet {
public:
  uint8_t hash[MAX_HASH_SIZE]{};
  void calculatePacketHash(uint8_t* h)const {memcpy(h,hash,MAX_HASH_SIZE);}
};
}
#define RADIO_CLASS SX1262
#define P_LORA_DIO_1 39
#ifdef HELTEC_E290_2W
#define SX126X_RXEN 17
#define SX126X_TXEN -1
#elif defined(SEEED_XIAO_S3)
#define SX126X_RXEN 38
#define SX126X_TXEN -1
#endif
#define SX126X_DIO3_TCXO_VOLTAGE 1.8
#define SX126X_DIO2_AS_RF_SWITCH true
#define SX126X_CURRENT_LIMIT 140
#define RADIOLIB_ERR_NONE 0
#define RADIOLIB_SHAPING_NONE 0
#define RADIOLIB_SHAPING_0_3 1
#define RADIOLIB_SHAPING_0_5 2
#define RADIOLIB_SHAPING_0_7 3
#define RADIOLIB_SHAPING_1_0 4
class SX1262 {
public:
  void clearDio1Action(){}
  void setRfSwitchPins(int,int){}
  int beginFSK(float,float,float,float,int power,int,float,bool){return power==TEST_DRIVE ? 0 : -1;}
  int begin(float,float,int,int,int,int power,int,float,bool){return power==TEST_DRIVE ? 0 : -1;}
  int setDataShaping(uint8_t){return 0;}
  int setSyncWord(uint8_t*,int){return 0;}
  int variablePacketLengthMode(int){return 0;}
  int setCRC(int,int=0,int=0,bool=false){return 0;}
  int setWhitening(bool,int){return 0;}
  int explicitHeader(){return 0;}
  int invertIQ(bool){return 0;}
  int forceLDRO(bool){return 0;}
  int setDio2AsRfSwitch(bool){return 0;}
  int setCurrentLimit(int){return 0;}
  int setRxBoostedGainMode(bool){return 0;}
  int startReceive(){return 0;}
  int standby(){return 0;}
  int start_result=0;
  int startTransmit(const uint8_t*,size_t){return start_result;}
  int finishTransmit(){return 0;}
  size_t getPacketLength(){return 0;}
  int readData(uint8_t*,size_t){return 0;}
};
struct BoardMock {
  unsigned before=0, after=0;
  void onBeforeTransmit(){++before;}
  void onAfterTransmit(){++after;}
  bool inhibit=false;
  void setInhibitSleep(bool v){inhibit=v;}
};
extern BoardMock board;
inline bool radio_init(){return true;}
typedef int esp_err_t;
typedef unsigned esp_ota_handle_t;
typedef unsigned esp_ota_img_states_t;
struct esp_partition_t {uint32_t address,size;};
extern esp_partition_t app0,app1,otadata;
extern const esp_partition_t* running;
extern const esp_partition_t* selected;
extern std::vector<uint8_t> flash;
extern size_t cursor;
extern unsigned ota_begins;
constexpr int ESP_OK=0,ESP_PARTITION_TYPE_APP=0,ESP_PARTITION_TYPE_DATA=1;
constexpr int ESP_PARTITION_SUBTYPE_APP_OTA_0=16,ESP_PARTITION_SUBTYPE_APP_OTA_1=17,ESP_PARTITION_SUBTYPE_DATA_OTA=0;
constexpr unsigned OTA_WITH_SEQUENTIAL_WRITES=0xfffffffeu,ESP_OTA_IMG_PENDING_VERIFY=1;
inline const esp_partition_t* esp_ota_get_running_partition(){return running;}
inline const esp_partition_t* esp_partition_find_first(int type,int subtype,const char*){return type==1?&otadata:subtype==16?&app0:&app1;}
inline const esp_partition_t* esp_ota_get_next_update_partition(const void*){return running==&app0?&app1:&app0;}
inline int esp_ota_abort(esp_ota_handle_t){return 0;}
inline int esp_ota_begin(const esp_partition_t* p,unsigned size,esp_ota_handle_t* h){
  if(p==running||size!=OTA_WITH_SEQUENTIAL_WRITES)throw std::runtime_error("wrong erase target");
  flash.assign(p->size,0xff);cursor=0;*h=1;++ota_begins;return 0;
}
inline int esp_ota_write(esp_ota_handle_t,const void* data,size_t n){if(cursor+n>flash.size())return -1;memcpy(flash.data()+cursor,data,n);cursor+=n;return 0;}
inline int esp_ota_end(esp_ota_handle_t){return 0;}
inline int esp_ota_set_boot_partition(const esp_partition_t* p){selected=p;return 0;}
inline int esp_partition_read(const esp_partition_t* p,size_t off,void* d,size_t n){if(p==running||off+n>flash.size())return -1;memcpy(d,flash.data()+off,n);return 0;}
inline int esp_ota_get_state_partition(const esp_partition_t*,esp_ota_img_states_t* s){*s=0;return 0;}
inline int esp_ota_mark_app_valid_cancel_rollback(){return 0;}
typedef void* esp_timer_handle_t;
struct esp_timer_create_args_t {void (*callback)(void*);const char* name;};
inline int esp_timer_create(esp_timer_create_args_t*,esp_timer_handle_t* t){*t=(void*)1;return 0;}
inline int esp_timer_start_once(esp_timer_handle_t,uint64_t){return 0;}
inline int esp_timer_stop(esp_timer_handle_t){return 0;}
inline int esp_timer_delete(esp_timer_handle_t){return 0;}
