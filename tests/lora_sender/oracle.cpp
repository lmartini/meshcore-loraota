// SPDX-License-Identifier: MIT
#include "Protocol.h"
#include <cstring>
using namespace lora_sender;
extern "C" size_t oracle_frame(const uint8_t* data,size_t n,const uint8_t* key,uint8_t* out) {
  return makeFrame(DATA,0x12345678,0xabcdef00,data,n,key,out);
}
struct Bytes:ImageReader {
  const uint8_t* data; uint32_t length;
  Bytes(const uint8_t* p,uint32_t n):data(p),length(n) {}
  uint32_t size() const override { return length; }
  bool read(uint32_t o,uint8_t* p,size_t n) override { if(o>length||n>length-o)return false;memcpy(p,data+o,n);return true; }
};
extern "C" bool oracle_image(const uint8_t* data,uint32_t n,uint8_t* hash) {
  Bytes image(data,n); ImageInfo info; const char* error;
  if(!inspectImage(image,info,error)) return false;
  memcpy(hash,info.sha,32); return true;
}
