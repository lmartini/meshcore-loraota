// SPDX-License-Identifier: MIT
#include "Protocol.h"
#include "BlockIO.h"
#include "Buttons.h"
#include <vector>
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace lora_sender;
struct Memory:BlockBackend {
  std::vector<uint8_t> bytes=std::vector<uint8_t>(3*4096,0x5a);
  unsigned operations=0; int fail=0;
  size_t size() const override { return bytes.size(); }
  size_t eraseSize() const override { return 4096; }
  bool read(size_t o,void* d,size_t n) override { if(fail==1) return false; memcpy(d,bytes.data()+o,n); return true; }
  bool erase(size_t o,size_t n) override { ++operations; if(fail==2) return false; memset(bytes.data()+o,0xff,n); return true; }
  bool write(size_t o,const void* d,size_t n) override { ++operations; if(fail==3) return false; memcpy(bytes.data()+o,d,n); return true; }
};
struct Image:ImageReader {
  std::vector<uint8_t> bytes;
  explicit Image(size_t n):bytes(n,0xa5) {
    auto put=[&](size_t o,uint32_t v){ for(int i=0;i<4;i++) bytes[o+i]=uint8_t(v>>(8*i)); };
    put(0,MAILBOX); put(4,APP_START+65);
    memcpy(bytes.data()+1016,"MeshCoreLoRaOTA1",16);
    put(1032,1);put(1036,4631);put(1040,APP_START);put(1044,0);
  }
  uint32_t size() const override { return bytes.size(); }
  bool read(uint32_t o,uint8_t* d,size_t n) override { if(o>size()||n>size()-o)return false;memcpy(d,bytes.data()+o,n);return true; }
};
int main() {
  Session s{};
  const char* valid="session 912.123456 00112233445566778899aAbBcCdDeEfF\r\n";
  assert(parseSession(valid,s)&&s.frequency==912123456&&s.key[15]==0xff);
  for(size_t n=0;n<strlen(valid)-2;++n) {
    std::vector<char> short_input(valid,valid+n); short_input.push_back(0);
    assert(!parseSession(short_input.data(),s));
  }
  const char* bad[]={"session 912 00000000000000000000000000000000","session 862.99 00112233445566778899aabbccddeeff",
    "session 928.000001 00112233445566778899aabbccddeeff","session nan 00112233445566778899aabbccddeeff",
    "session 912.1234567 00112233445566778899aabbccddeeff","session 912 00112233445566778899aabbccddeeff trailing"};
  for(auto p:bad) assert(!parseSession(p,s));
  Memory memory; BlockIO io(memory); assert(io.valid());
  std::vector<uint8_t> data(1700); for(size_t i=0;i<data.size();++i)data[i]=uint8_t(i);
  assert(io.write(4090,data.data(),data.size()));
  for(size_t i=0;i<memory.size();++i) assert(memory.bytes[i]==(i>=4090&&i<5790?data[i-4090]:0x5a));
  unsigned before=memory.operations;
  assert(!io.write(UINT64_MAX,data.data(),1)); assert(!io.write(memory.size()-10,data.data(),11));
  assert(!io.read(memory.size()+1,data.data(),0)); assert(memory.operations==before);
  for(int failure=1;failure<=3;++failure) { memory.fail=failure; assert(!io.write(0,data.data(),512)); }
  Button b;
  assert(b.update(true,0)==Button::None); assert(b.update(false,20)==Button::None); assert(b.update(false,60)==Button::None);
  b.update(true,100); b.update(true,131);
  assert(b.update(true,2130)==Button::None); assert(b.update(true,2131)==Button::Long);
  b.update(false,2140); assert(b.update(false,2180)==Button::None);
  b.update(true,2200); b.update(true,2240); b.update(false,2300); assert(b.update(false,2340)==Button::Short);
  Button wrap; wrap.update(false,0xfffffff0u); wrap.update(true,0xfffffff1u); wrap.update(true,32);
  assert(wrap.update(true,2032)==Button::Long);
  Image img(2053); ImageInfo info{}; const char* error;
  assert(inspectImage(img,info,error)&&info.board==4631&&info.size==2053);
  img.bytes[4]&=0xfe; assert(!inspectImage(img,info,error)); img.bytes[4]|=1;
  memcpy(img.bytes.data()+128,img.bytes.data()+1016,32); assert(!inspectImage(img,info,error));
  memset(img.bytes.data()+128,0xa5,32); img.bytes[1036]=0; assert(!inspectImage(img,info,error));
  puts("PASS: session parsing, image checks, cross-sector writes/bounds/faults, button debounce/hold/wrap");
}
