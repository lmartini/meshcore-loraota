// SPDX-License-Identifier: MIT
#include <helpers/esp32/lora_ota/Receiver.h>
#include <helpers/esp32/lora_ota/SessionRecord.h>
#include "Protocol.h"
#include "Sessions.h"
#include <vector>
#include <array>
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace lora_sender;
struct Image:ImageReader {
  std::vector<uint8_t> bytes;
  explicit Image(size_t n=65552):bytes(n,0xa5) {
    bytes[0]=0xe9;bytes[1]=3;bytes[12]=9;bytes[13]=0;
    lota_put32(bytes.data()+32,0xabcd5432);
    // Ordinary scanner string is NOT a firmware marker.
    memcpy(bytes.data()+128,"MeshCoreLoRaOTA1",17);
    memcpy(bytes.data()+1016,"MeshCoreLoRaOTA1",16);
    lota_put32(bytes.data()+1032,1);lota_put32(bytes.data()+1036,TEST_BOARD);
    lota_put32(bytes.data()+1040,ESP32_APP_START);lota_put32(bytes.data()+1044,0);
  }
  uint32_t size()const override{return bytes.size();}
  bool read(uint32_t o,uint8_t* d,size_t n)override {
    if(o>bytes.size()||n>bytes.size()-o)return false;
    memcpy(d,bytes.data()+o,n);return true;
  }
};
struct Store {
  Image inactive;
  std::vector<uint8_t> running=std::vector<uint8_t>(8192,0x42);
  unsigned begins=0,writes=0,matches=0,finishes=0;
  bool latched=false,committed=false,fail_begin=false,fail_write=false,fail_finish=false;
  static bool begin(void* p,const lota_manifest_t* m) {
    auto& s=*static_cast<Store*>(p);s.latched=true;++s.begins;
    if(s.fail_begin)return false;
    s.inactive.bytes.assign(m->size,0xff);return true;
  }
  static bool write(void* p,uint32_t o,const uint8_t* d,size_t n) {
    auto& s=*static_cast<Store*>(p);assert(s.latched);++s.writes;
    if(s.fail_write)return false;
    assert(o+n<=s.inactive.size());memcpy(s.inactive.bytes.data()+o,d,n);return true;
  }
  static bool matches_(void* p,uint32_t o,const uint8_t* d,size_t n) {
    auto& s=*static_cast<Store*>(p);++s.matches;
    return o+n<=s.inactive.size()&&!memcmp(s.inactive.bytes.data()+o,d,n);
  }
  static bool finish(void* p,const lota_manifest_t* m) {
    auto& s=*static_cast<Store*>(p);++s.finishes;
    ImageInfo info{};const char* error;
    if(s.fail_finish||!inspectImage(s.inactive,info,error)||info.board!=m->board||memcmp(info.sha,m->sha256,32))return false;
    s.committed=true;return true;
  }
  lota_storage_t callbacks(){return {begin,write,matches_,finish};}
  void intact(){for(uint8_t b:running)assert(b==0x42);}
};
const Session session={912000000,{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}};
struct Link:Transport {
  lota_receiver_t receiver{};Store store;
  std::vector<uint8_t> reply;
  uint32_t clock=0;unsigned sender_level=0,receiver_level=0,configs=0;
  bool drop=false,drop_begin=false,drop_first=false,drop_end=false;
  bool did_begin=false,did_first=false,did_end=false;unsigned fsk=0;
  Link(){reset();}
  void reset(){lota_receiver_init(&receiver,TEST_BOARD,session.key,store.callbacks(),&store);reply.clear();receiver_level=sender_level=0;}
  bool adaptive()const override{return true;}
  uint32_t now()const override{return clock;}
  bool send(const uint8_t* p,size_t n)override {
    if(sender_level!=receiver_level)return true;
    uint8_t out[252];size_t len=lota_receive(&receiver,p,n,out);
    if(receiver.config_pending) {
      ++configs;receiver.config_pending=false;
      receiver_level=receiver.fsk?4:receiver.bw==6?3:receiver.sf==5?2:receiver.sf==6?1:0;
    }
    bool lost=drop;
    if(drop_begin&&p[3]==BEGIN&&!did_begin){did_begin=true;lost=true;}
    if(drop_first&&p[3]==DATA&&!did_first){did_first=true;lost=true;}
    if(drop_end&&p[3]==END&&!did_end){did_end=true;lost=true;}
    if(len&&!lost)reply.assign(out,out+len);
    return true;
  }
  int receive(uint8_t* p,size_t cap)override {
    if(reply.empty())return 0;
    assert(reply.size()<=cap);int n=reply.size();memcpy(p,reply.data(),n);reply.clear();return n;
  }
  bool configure(uint8_t sf,uint8_t bw,uint8_t cr)override {
    assert(cr==1);sender_level=bw==6?3:sf==5?2:sf==6?1:0;return true;
  }
  bool configureFSK()override{sender_level=4;++fsk;return true;}
};
void until(Sender& s,Link& l,uint32_t stop=180000) {
  while(s.active()&&l.clock<stop){s.tick(l);l.clock+=2;}
  if(s.state()!=Sender::State::Complete)fprintf(stderr,"sender error: %s\n",s.error());
  assert(s.state()==Sender::State::Complete);l.store.intact();
}
size_t request(lota_receiver_t& r,uint8_t type,uint32_t transfer,uint32_t off,const uint8_t* payload,size_t n,uint8_t* out) {
  uint8_t frame[252];size_t len=makeFrame(type,transfer,off,payload,n,session.key,frame);
  return lota_receive(&r,frame,len,out);
}
void start(lota_receiver_t& r,const ImageInfo& info,uint32_t id=10) {
  uint8_t m[44],out[252];lota_put32(m,info.board);lota_put32(m+4,appStart(info.board));lota_put32(m+8,info.size);memcpy(m+12,info.sha,32);
  assert(request(r,BEGIN,id,0,m,sizeof(m),out)==29&&out[12]==READY);
}
int main() {
  Image image;ImageInfo info{};const char* error;
  assert(inspectImage(image,info,error)&&info.board==TEST_BOARD);
  // Every registered S3 ID must pass the real companion image scanner.
  const uint32_t additional[]={
#define LOTA_S3(profile,id,mb,drive,label) id,
#include "S3Boards.def"
#undef LOTA_S3
  };
  for(uint32_t id:additional) {
    lota_put32(image.bytes.data()+1036,id);
    assert(esp32BoardName(id)&&appStart(id)==ESP32_APP_START);
    assert(maxImageSize(id)==MAX_IMAGE_SIZE);
    assert(inspectImage(image,info,error)&&info.board==id);
  }
  lota_put32(image.bytes.data()+1036,4099);
  assert(!esp32BoardName(4099)&&!inspectImage(image,info,error));
  lota_put32(image.bytes.data()+1036,TEST_BOARD);
  // Reject wrong MCU, merged bootloader, marker mismatches and duplicates.
  auto saved=image.bytes;
  image.bytes[12]=0;assert(!inspectImage(image,info,error));image.bytes=saved;
  image.bytes[32]=0;assert(!inspectImage(image,info,error));image.bytes=saved;
  lota_put32(image.bytes.data()+1036,4631);assert(!inspectImage(image,info,error));image.bytes=saved;
  memcpy(image.bytes.data()+2048,image.bytes.data()+1016,32);assert(!inspectImage(image,info,error));image.bytes=saved;
  assert(inspectImage(image,info,error));
  for(bool lost:{false,true}) {
    Link link;link.drop_begin=link.drop_first=link.drop_end=lost;Sender sender;sender.allowFSK(true);
    assert(sender.begin(image,info,session,123));until(sender,link);
    assert(link.store.committed&&link.store.inactive.bytes==image.bytes&&link.fsk>0);
    assert(link.store.begins==1&&link.store.finishes==1);
    if(lost)assert(link.store.matches>0&&sender.retries()>=3);
  }
  // Largest legal ESP32 image exceeds old nRF cap, real sender and receiver.
  Image maximum(MAX_IMAGE_SIZE);ImageInfo large{};assert(inspectImage(maximum,large,error));
  Link bulk;Sender big;assert(big.begin(maximum,large,session,321));until(big,bulk);
  maximum.bytes.push_back(0);assert(!inspectImage(maximum,large,error));
  // Authentication, length fuzz, bounds, failed storage and stale control IDs.
  Link link;uint8_t out[252],frame[252],payload[224]{};
  // Reject an otherwise valid image for the other PA before touching flash.
  uint8_t wrong[44]{};
  lota_put32(wrong,TEST_BOARD==E290_BOARD ? E290_2W_BOARD : E290_BOARD);
  lota_put32(wrong+4,ESP32_APP_START);lota_put32(wrong+8,info.size);
  assert(request(link.receiver,BEGIN,10,0,wrong,44,out)==29 && out[12]==BAD_IMAGE);
  assert(!link.store.latched);
  start(link.receiver,info);
  size_t n=makeFrame(DATA,10,0,image.bytes.data(),CHUNK,session.key,frame);
  for(size_t len=0;len<n;++len)assert(lota_receive(&link.receiver,frame,len,out)==0);
  frame[n-1]^=1;assert(lota_receive(&link.receiver,frame,n,out)==0);frame[n-1]^=1;
  assert(!link.store.latched);
  assert(lota_receive(&link.receiver,frame,n,out)==29&&out[12]==WRITTEN);
  assert(link.receiver.started&&link.store.latched&&link.receiver.next==CHUNK);
  assert(request(link.receiver,DATA,10,CHUNK*3,image.bytes.data(),CHUNK,out)==29&&out[12]==BAD_STATE);
  memcpy(payload,image.bytes.data(),CHUNK);payload[50]^=1;
  assert(request(link.receiver,DATA,10,0,payload,CHUNK,out)==29&&out[12]==BAD_IMAGE);
  uint8_t config[]={12,0,4}; // arbitrary valid slow profile, not in sender menu
  assert(request(link.receiver,CONFIG,10,20,config,3,out)==29&&out[3]==CONFIG_ACK);
  assert(link.receiver.sf==12&&link.receiver.bw==0&&link.receiver.cr==4);
  assert(request(link.receiver,CONFIG,10,19,config,3,out)==0);
  config[0]=13;assert(request(link.receiver,CONFIG,10,21,config,3,out)==0);
  uint8_t fsk[10];lota_put32(fsk,100000);lota_put32(fsk+4,25000);fsk[8]=0x19;fsk[9]=9;
  assert(request(link.receiver,CONFIG_FSK,10,22,fsk,10,out)==29&&link.receiver.fsk);
  lota_put32(fsk,300001);assert(request(link.receiver,CONFIG_FSK,10,23,fsk,10,out)==0);
  for(unsigned failure=0;failure<3;++failure) {
    Link f;f.store.fail_begin=failure==0;f.store.fail_write=failure==1;f.store.fail_finish=failure==2;
    Sender s;assert(s.begin(image,info,session,100+failure));
    for(unsigned i=0;i<100000&&s.active();++i){s.tick(f);f.clock+=2;}
    assert(s.state()==Sender::State::Failed&&!f.store.committed&&f.store.latched);f.store.intact();
  }
  // Valid HMAC but corrupt manifest digest must never commit the candidate.
  Link corrupt;ImageInfo bad=info;bad.sha[0]^=1;Sender cs;assert(cs.begin(image,bad,session,220));
  while(cs.active()&&corrupt.clock<180000){cs.tick(corrupt);corrupt.clock+=2;}
  assert(cs.state()==Sender::State::Failed&&!corrupt.store.committed);corrupt.store.intact();
  // A reset loses RAM offsets. The saved key allows a fresh transfer from 0.
  link.reset();assert(link.receiver.next==0&&link.store.latched);
  Sender retry;assert(retry.begin(image,info,session,998));until(retry,link);
  assert(link.store.committed&&link.store.inactive.bytes==image.bytes);
  // Beacon is wire-compatible and contains only a derived ID, never the key.
  uint8_t beacon[40],id[8];uint32_t board;
  lota_discovery(session.key,TEST_BOARD,session.frequency,true,beacon);
  assert(companion_ota::readBeacon(beacon,40,session.frequency,board,id)&&board==TEST_BOARD);
  assert(companion_ota::verifyBeacon(beacon,40,session));
  beacon[12]^=1;assert(!companion_ota::verifyBeacon(beacon,40,session));
  using namespace esp32_lora_ota;
  SessionRecord record{0x31523353,0x10000,912000000,600,1,{},0};memcpy(record.key,session.key,16);record.crc=recordCRC(record);
  assert(validRecord(record));
  for(size_t i=0;i<sizeof(record);++i){auto b=record;reinterpret_cast<uint8_t*>(&b)[i]^=1;assert(!validRecord(b));}
  assert(lota_link_idle_ms(7,5,1,false,0)==10000);
  assert(lota_link_idle_ms(5,6,1,true,300000)==10000);
  assert(lota_link_idle_ms(12,0,4,false,0)>10000);
  assert(lota_completion_wait_ms(10000)==30000);
  puts("PASS: S3 images, max-size transfer, lost BEGIN/DATA/END ACKs, duplicates, SHA rejection, authentication, arbitrary config, flash faults, reset/retry, beacon interop, persisted-record corruption, LP-1.6 timers");
}
