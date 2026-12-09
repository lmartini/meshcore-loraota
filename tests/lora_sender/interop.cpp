// SPDX-License-Identifier: MIT
#include "Protocol.h"
#include "sha256/sha256.h"
extern "C" {
#include "receiver.h"
}
#include <vector>
#include <set>
#include <cstring>
#include <cassert>
#include <cstdio>
using namespace lora_sender;
struct Image:ImageReader {
  std::vector<uint8_t> bytes;
  Image(uint32_t size,uint32_t board):bytes(size) {
    for(uint32_t i=0;i<size;i++)bytes[i]=uint8_t(i*17+3);
    lota_put32(bytes.data(),MAILBOX);lota_put32(bytes.data()+4,APP_START+65);
    memcpy(bytes.data()+256,"MeshCoreLoRaOTA1",16);
    lota_put32(bytes.data()+272,1);lota_put32(bytes.data()+276,board);
    lota_put32(bytes.data()+280,APP_START);lota_put32(bytes.data()+284,0);
  }
  uint32_t size() const override { return bytes.size(); }
  bool read(uint32_t o,uint8_t* p,size_t n) override { if(o>size()||n>size()-o)return false;memcpy(p,bytes.data()+o,n);return true; }
};
struct Radio:Transport {
  lota_receiver_t receiver{}; std::vector<uint8_t> flash,ack;
  std::set<uint64_t> dropped;
  uint32_t clock=0,begin_count=0,finish_count=0; bool lose=false,lose_all=false,fail_write=false,bad_hash=false,corrupt=false;
  static bool beginImage(void* c,const lota_manifest_t* m) { auto& r=*static_cast<Radio*>(c);r.begin_count++;r.flash.assign(m->size,0xff);return true; }
  static bool writeImage(void* c,uint32_t o,const uint8_t* p,size_t n) {
    auto& r=*static_cast<Radio*>(c);if(r.fail_write&&o>=224)return false;
    memcpy(r.flash.data()+o,p,n);return true;
  }
  static bool matches(void* c,uint32_t o,const uint8_t* p,size_t n) { auto& r=*static_cast<Radio*>(c);return !memcmp(r.flash.data()+o,p,n); }
  static bool finish(void* c,const lota_manifest_t* m) {
    auto& r=*static_cast<Radio*>(c);r.finish_count++;
    SHA256_CTX sha;uint8_t hash[32];sha256_init(&sha);sha256_update(&sha,r.flash.data(),r.flash.size());sha256_final(&sha,hash);
    return !r.bad_hash&&!memcmp(hash,m->sha256,32);
  }
  Radio(uint32_t board,const Session& s) { lota_storage_t storage={beginImage,writeImage,matches,finish};lota_receiver_init(&receiver,board,s.key,storage,this); }
  bool send(const uint8_t* p,size_t n) override {
    uint8_t response[LOTA_FRAME_MAX];size_t count=lota_receive(&receiver,p,n,response);
    ack.assign(response,response+count);
    uint64_t id=uint64_t(p[3])<<32|lota_get32(p+8);
    bool first=dropped.insert(id).second;
    if(lose_all||(lose&&first&&(p[3]!=DATA||lota_get32(p+8)%(7*CHUNK)==0)))ack.clear();
    if(corrupt&&first&&!ack.empty())ack.back()^=1;
    return true;
  }
  int receive(uint8_t* p,size_t cap) override { assert(ack.size()<=cap);int n=ack.size();memcpy(p,ack.data(),n);ack.clear();return n; }
  uint32_t now() const override { return clock; }
};
static void run(Sender& sender,Radio& radio) {
  for(unsigned i=0;sender.active()&&i<200000;++i){sender.tick(radio);radio.clock+=100;}
  assert(!sender.active());
}
int main() {
  Session session{};assert(parseSession("session 912.000 00112233445566778899aabbccddeeff",session));
  for(uint32_t board:{3401u,4631u,9033u}) for(uint32_t size:{1025u,APP_END-APP_START}) {
    Image image(size,board);ImageInfo info{};const char* error;assert(inspectImage(image,info,error));
    Radio radio(board,session);radio.lose=true;Sender sender;assert(sender.begin(image,info,session,123));run(sender,radio);
    assert(sender.state()==Sender::State::Complete&&radio.flash==image.bytes&&radio.begin_count==1&&radio.finish_count==1&&sender.retries()>0);
  }
  Image image(4097,4631);ImageInfo info{};const char* error;assert(inspectImage(image,info,error));
  for(int mode=0;mode<5;++mode) {
    Radio radio(mode==0?3401:4631,session);Sender sender;
    radio.lose_all=mode==1;radio.fail_write=mode==2;radio.bad_hash=mode==3;radio.corrupt=mode==4;
    radio.clock=0xfffffff0u;
    assert(sender.begin(image,info,session,124));run(sender,radio);
    if(mode==4) assert(sender.state()==Sender::State::Complete&&sender.retries()>0);
    else assert(sender.state()==Sender::State::Failed);
    if(mode<2) assert(radio.begin_count==0&&!sender.dataSent());
    if(mode==2||mode==3) assert(sender.dataSent());
  }
  Radio radio(4631,session);Sender sender;assert(sender.begin(image,info,session,125));
  sender.tick(radio);sender.tick(radio);sender.tick(radio); // first DATA has reached receiver
  sender.cancel();assert(sender.state()==Sender::State::Cancelled&&sender.dataSent()&&radio.receiver.started);
  assert(sender.begin(image,info,session,126));run(sender,radio);
  assert(sender.state()==Sender::State::Complete&&radio.flash==image.bytes);
  puts("PASS: real bootloader receiver interoperability on all tested boards; max image; lost/corrupt ACKs; timeout wrap; board/flash/hash rejection; cancelled transfer restart");
}
