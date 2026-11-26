#include <initializer_list>
#include "Sessions.h"
extern "C" {
#include "receiver.h"
}
#include <assert.h>
#include <string.h>
#include <stdio.h>
using namespace companion_ota;
int main() {
  uint8_t peer[32]={1},other[32]={2};
  Pending p{};Entry e{};
  const char* reply="OK loraota 912.123456 600s; starts in 10s; key=00112233445566778899aabbccddeeff";
  assert(track(p,peer,"start loraota 912.123456 600",100));
  assert(!capture(p,other,"other",reply,101,e));
  assert(!capture(p,peer,"node",reply,120101,e));
  assert(capture(p,peer,"node",reply,200,e));
  assert(validEntry(e)&&e.session.frequency==912123456&&e.session.key[15]==0xff);
  assert(!capture(p,peer,"node",reply,201,e));
  assert(track(p,peer,"ab|start loraota 912.123456 600",0xfffffff0));
  assert(!capture(p,peer,"node",reply,10,e));
  const char* prefixed="ab|OK loraota 912.123456 600s; starts in 10s; key=00112233445566778899aabbccddeeff";
  assert(capture(p,peer,"node",prefixed,10,e));
  const char* invalid[]={"start loraota nan 600","start loraota 929 600","start loraota 912 0","start loraota 912 3601","start loraota 912 600 extra","start loraota 912.1234567 600"};
  for(auto text:invalid)assert(!track(p,peer,text,0));
  const char* bad[]={
    "OK loraota 913.123456 600s; starts in 10s; key=00112233445566778899aabbccddeeff",
    "OK loraota 912.123456 601s; starts in 10s; key=00112233445566778899aabbccddeeff",
    "OK loraota 912.123456 600s; starts in 10s; key=00000000000000000000000000000000",
    "OK loraota 912.123456 600s; starts in 10s; key=00112233445566778899aabbccddeeffz"};
  for(auto text:bad){assert(track(p,peer,"start loraota 912.123456 600",0));assert(!capture(p,peer,"node",text,1,e));}
  for(size_t len=0;len<strlen(reply);++len){char b[128]{};memcpy(b,reply,len);assert(track(p,peer,"start loraota 912.123456 600",0));assert(!capture(p,peer,"node",b,1,e));}
  uint8_t packet[40],id[8];uint32_t board;
  for(uint32_t target: {3401u,4631u})for(bool recovery: {false,true}) {
    assert(lota_discovery(e.session.key,target,e.session.frequency,recovery,packet)==40);
    assert(readBeacon(packet,40,e.session.frequency,board,id)&&board==target);
    assert(verifyBeacon(packet,40,e.session));
    for(unsigned i=0;i<40;++i){packet[i]^=1;assert(!verifyBeacon(packet,40,e.session));packet[i]^=1;}
    for(unsigned n=0;n<40;++n)assert(!verifyBeacon(packet,n,e.session));
    auto wrong=e.session;wrong.key[0]^=1;assert(!verifyBeacon(packet,40,wrong));
    wrong=e.session;wrong.frequency++;assert(!verifyBeacon(packet,40,wrong));
    for(unsigned i=0;i<=40-16;++i)assert(memcmp(packet+i,e.session.key,16));
  }
  puts("PASS: management reply binding, prefixes, timeout/wrap, replay rejection, malformed/truncated replies; both receiver boards' discovery frames and tampering");
}
