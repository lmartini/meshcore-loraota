// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
namespace lora_sender {
constexpr uint32_t APP_START=0x26000, APP_END=0xd4000, MAILBOX=0x2003ff80;
// Board identity fixes the linked application address; never infer it from PC.
constexpr uint32_t XIAO_BOARD=52840, PROMICRO_E22_BOARD=9033;
// ESP32 images are position independent between OTA slots. appStart is the
// wire/layout identifier, NOT the physical address written by the receiver.
constexpr uint32_t XIAO_S3_BOARD=3233, ESP32_APP_START=0x10000;
constexpr uint32_t E290_BOARD=2900, E290_2W_BOARD=2902;
// Build the target, sender and host-tool lists from the same hardware IDs.
#define LOTA_S3(profile,id,mb,drive,label) struct Profile_##profile { \
  enum { Board=id, FlashMiB=mb, Drive=drive }; };
namespace s3 {
#include "S3Boards.def"
}
#undef LOTA_S3
inline const char* esp32BoardName(uint32_t board) {
  switch (board) {
    case XIAO_S3_BOARD: return "XIAO S3 WIO";
    case E290_BOARD: return "E290";
    case E290_2W_BOARD: return "E290 2W";
#define LOTA_S3(profile,id,mb,drive,label) case id: return label;
#include "S3Boards.def"
#undef LOTA_S3
    default: return nullptr;
  }
}
inline bool isESP32Board(uint32_t board) { return esp32BoardName(board)!=nullptr; }
constexpr uint32_t MAX_IMAGE_SIZE=0x330000; // one default_8MB OTA app slot
inline uint32_t maxImageSize(uint32_t board) {
  return isESP32Board(board) ? MAX_IMAGE_SIZE :
    (board==XIAO_BOARD ? APP_END-0x27000 :
     (board==3401 || board==4631 || board==PROMICRO_E22_BOARD ? APP_END-APP_START : 0));
}
inline bool esp32ImageHeader(const uint8_t* p, size_t n) {
  // Raw ESP32-S3 app: 24-byte image header, segment header, app descriptor.
  return n>=36 && p[0]==0xe9 && p[1]>0 && p[1]<=16 &&
    p[12]==9 && p[13]==0 && p[32]==0x32 && p[33]==0x54 &&
    p[34]==0xcd && p[35]==0xab;
}
inline uint32_t appStart(uint32_t board) {
  return isESP32Board(board) ? ESP32_APP_START : board==XIAO_BOARD ? 0x27000 : (board==3401 || board==4631 || board==PROMICRO_E22_BOARD ? APP_START : 0);
}
constexpr size_t CHUNK=224, FRAME_MAX=252;
enum : uint8_t { BEGIN=1, DATA=2, END=3, CONFIG=5, CONFIG_FSK=6, STATUS=4, CONFIG_ACK=130, ACK=128 };
enum : uint8_t { READY=0, WRITTEN=1, DONE=2, BAD_STATE=3, BAD_IMAGE=4, IO_ERROR=5 };
struct Session { uint32_t frequency; uint8_t key[16]; };
struct ImageInfo { uint32_t board, size; uint8_t sha[32]; };
class ImageReader {
public:
  virtual ~ImageReader()=default;
  virtual uint32_t size() const=0;
  virtual bool read(uint32_t offset,uint8_t* buffer,size_t length)=0;
};
class Transport {
public:
  virtual ~Transport()=default;
  virtual bool send(const uint8_t* data,size_t length)=0; // returns with RX armed
  virtual int receive(uint8_t* data,size_t capacity)=0;
  virtual uint32_t now() const=0;
  virtual bool configureFSK() { return false; }
  virtual bool adaptive() const { return false; }
  virtual bool configure(uint8_t, uint8_t, uint8_t) { return false; }
};
bool parseSession(const char* text,Session& session);
bool inspectImage(ImageReader& image,ImageInfo& info,const char*& error);
void hmac(const uint8_t key[16],const uint8_t* data,size_t length,uint8_t out[32]);
size_t makeFrame(uint8_t type,uint32_t transfer,uint32_t offset,const uint8_t* data,
                 size_t length,const uint8_t key[16],uint8_t* out);
class Sender {
public:
  enum class State { Idle, Begin, Data, End, Complete, Failed, Cancelled };
  bool begin(ImageReader& image,const ImageInfo& info,const Session& session,uint32_t transfer);
  void tick(Transport& radio);
  void cancel();
  void allowFSK(bool enabled) { if(!active())allow_fsk_=enabled; }
  // HSM only, between leases after a durable block and receiver idle
  // fallback. Retain the transfer, CONFIG sequence, offset and speed ceiling.
  bool resumeAfterIdle() {
    if(state_!=State::Data || waiting() || !offset_) return false;
    level_=clean_=retry_events_=0;
    fast_start_done_=progress_clock_started_=false;
    return true;
  }
  bool probingFSK() const { return link_phase_==4; }
  bool active() const { return state_==State::Begin || state_==State::Data || state_==State::End; }
  bool waiting() const { return waiting_ || link_phase_!=0; }
  unsigned speedLevel() const { return level_; }
  bool recovering() const { return link_phase_==3; }
  bool dataSent() const { return data_sent_; }
  State state() const { return state_; }
  uint32_t offset() const { return offset_; }
  uint32_t size() const { return info_.size; }
  uint32_t retries() const { return retries_; }
  const char* error() const { return error_; }
private:
  void fail(const char* error);
  void changeSpeed(Transport&,uint8_t);
  void recoverLink(Transport&);
  static constexpr uint32_t NO_PROGRESS_MS=120000;
  uint32_t config_id_=0,link_at_=0,progress_at_=0,recovery_delay_=12000;
  bool progress_clock_started_=false,begin_recovery_=false;
  uint16_t clean_=0;
  uint8_t retry_events_=0,level_=0,target_=0,ceiling_=3,link_phase_=0;
  bool allow_fsk_=false;
  uint8_t probes_=0;
  bool packet_retried_=false,fast_start_done_=false;
  State state_=State::Idle;
  ImageReader* image_=nullptr;
  ImageInfo info_{}; Session session_{};
  uint32_t transfer_=0,offset_=0,sent_at_=0,retries_=0;
  uint8_t attempts_=0;
  bool waiting_=false,data_sent_=false;
  const char* error_="";
};
}
