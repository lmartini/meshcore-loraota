#ifdef MESHCORE_LORA_OTA_COMPANION
// SPDX-License-Identifier: MIT
#include "Sessions.h"
#include <string.h>
#include <stdio.h>
namespace companion_ota {
static bool number(const char*& p,uint32_t& value,unsigned limit) {
  value=0; unsigned n=0;
  while(*p>='0'&&*p<='9') { if(++n>limit)return false; value=value*10+unsigned(*p++-'0'); }
  return n!=0;
}
static bool frequency(const char*& p,uint32_t& hz) {
  uint32_t mhz=0,frac=0,scale=1000000;
  if(!number(p,mhz,3))return false;
  if(*p=='.') {
    ++p; unsigned n=0;
    while(*p>='0'&&*p<='9') { if(++n>6)return false; scale/=10; frac+=unsigned(*p++-'0')*scale; }
    if(!n)return false;
  }
  hz=mhz*1000000+frac; return hz>=863000000&&hz<=928000000;
}
bool parseFrequency(const char* p,uint32_t& hz) { return frequency(p,hz)&&!*p; }
static bool literal(const char*& p,const char* value) {
  const size_t n=strlen(value); if(strncmp(p,value,n))return false; p+=n; return true;
}
static const char* prefixOf(const char* p,char prefix[4]) {
  memset(prefix,0,4);
  if(strlen(p)>3&&p[2]=='|') { memcpy(prefix,p,3); p+=3; }
  return p;
}
bool parseArm(const char* text,uint32_t& hz,uint32_t& seconds,char prefix[4]) {
  const char* p=prefixOf(text,prefix);
  if(!literal(p,"start loraota "))return false;
  while(*p==' ')++p;
  if(!frequency(p,hz)||*p++!=' ')return false;
  while(*p==' ')++p;
  if(!number(p,seconds,4))return false;
  while(*p==' ')++p;
  return !*p&&seconds>=10&&seconds<=3600;
}
bool track(Pending& pending,const uint8_t peer[32],const char* text,uint32_t now) {
  Pending next{};
  if(!parseArm(text,next.frequency,next.seconds,next.prefix))return false;
  memcpy(next.peer,peer,32); next.since=now; next.active=true; pending=next; return true;
}
bool capture(Pending& pending,const uint8_t peer[32],const char* name,const char* text,uint32_t now,Entry& entry) {
  if(!pending.active||uint32_t(now-pending.since)>120000||memcmp(peer,pending.peer,32))return false;
  char prefix[4]; const char* p=prefixOf(text,prefix);
  if(strcmp(prefix,pending.prefix))return false;
  uint32_t hz=0,seconds=0,delay=0;
  if(!literal(p,"OK loraota ")||!frequency(p,hz)||!literal(p," ")||!number(p,seconds,4)||
     !literal(p,"s; starts in ")||!number(p,delay,2)||!literal(p,"s; key="))return false;
  if(hz!=pending.frequency||seconds!=pending.seconds||delay!=10||strlen(p)!=32)return false;
  char session[80]; snprintf(session,sizeof(session),"session %u.%06u %s",unsigned(hz/1000000),unsigned(hz%1000000),p);
  Entry next{};
  if(!lora_sender::parseSession(session,next.session))return false;
  memcpy(next.peer,peer,32); snprintf(next.name,sizeof(next.name),"%s",name);
  entry=next; pending.active=false; return true;
}
void sessionId(const uint8_t key[16],uint8_t id[8]) {
  const char label[]="MeshCoreLoRaOTA.discovery";
  uint8_t mac[32]; lora_sender::hmac(key,reinterpret_cast<const uint8_t*>(label),sizeof(label)-1,mac); memcpy(id,mac,8);
}
static uint32_t get32(const uint8_t* p) { return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24); }
bool readBeacon(const uint8_t* p,size_t n,uint32_t tuned,uint32_t& board,uint8_t id[8]) {
  if(n!=40||p[0]!='L'||p[1]!='O'||p[2]!=1||p[3]!=0x81||get32(p+8)!=tuned||p[20]>1||p[21]||p[22]||p[23])return false;
  board=get32(p+4); if(!lora_sender::appStart(board))return false;
  memcpy(id,p+12,8); return true;
}
bool verifyBeacon(const uint8_t* p,size_t n,const lora_sender::Session& s) {
  uint32_t board; uint8_t id[8],expected[8],mac[32];
  if(!readBeacon(p,n,s.frequency,board,id))return false;
  sessionId(s.key,expected); lora_sender::hmac(s.key,p,24,mac);
  uint8_t diff=0; for(unsigned i=0;i<8;++i)diff|=id[i]^expected[i];
  for(unsigned i=0;i<16;++i)diff|=p[24+i]^mac[i];
  return diff==0;
}
bool validEntry(const Entry& e) {
  uint8_t key=0,peer=0; for(auto x:e.session.key)key|=x; for(auto x:e.peer)peer|=x;
  return key&&peer&&memchr(e.name,0,sizeof(e.name))&&e.session.frequency>=863000000&&e.session.frequency<=928000000;
}
}
#endif
