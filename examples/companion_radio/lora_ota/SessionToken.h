// SPDX-License-Identifier: MIT
#pragma once
#include "Sessions.h"
#include <string.h>
#include <stdio.h>
namespace companion_ota {
// LOTA1: + hex(frequency LE32, peer[32], key[16], CRC32 LE32).
// Name is a local label, not part of the authorization or wire identity.
constexpr size_t SESSION_TOKEN_SIZE=119;
inline uint32_t tokenCRC(const uint8_t* p,size_t n){
  uint32_t c=~0u;while(n--){c^=*p++;for(unsigned i=0;i<8;++i)c=(c>>1)^(0xedb88320u&uint32_t(-int32_t(c&1)));}return ~c;
}
inline void tokenPut(uint8_t* p,uint32_t n){for(unsigned i=0;i<4;++i)p[i]=uint8_t(n>>(8*i));}
inline uint32_t tokenGet(const uint8_t* p){uint32_t n=0;for(unsigned i=0;i<4;++i)n|=uint32_t(p[i])<<(8*i);return n;}
inline int tokenHex(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;}
inline bool encodeSession(const Entry& e,char* out,size_t cap){
  if(cap<SESSION_TOKEN_SIZE||!validEntry(e))return false;
  uint8_t b[56];tokenPut(b,e.session.frequency);memcpy(b+4,e.peer,32);memcpy(b+36,e.session.key,16);tokenPut(b+52,tokenCRC(b,52));
  memcpy(out,"LOTA1:",6);const char* hex="0123456789abcdef";
  for(unsigned i=0;i<56;++i){out[6+2*i]=hex[b[i]>>4];out[7+2*i]=hex[b[i]&15];}out[118]=0;return true;
}
inline bool decodeSession(const char* text,Entry& result){
  if(strlen(text)!=118||strncmp(text,"LOTA1:",6))return false;
  uint8_t b[56];for(unsigned i=0;i<56;++i){int a=tokenHex(text[6+2*i]),c=tokenHex(text[7+2*i]);if(a<0||c<0)return false;b[i]=uint8_t((a<<4)|c);}
  if(tokenGet(b+52)!=tokenCRC(b,52))return false;
  Entry e{};e.session.frequency=tokenGet(b);memcpy(e.peer,b+4,32);memcpy(e.session.key,b+36,16);
  snprintf(e.name,sizeof(e.name),"OTA-%02x%02x%02x%02x",e.peer[0],e.peer[1],e.peer[2],e.peer[3]);
  if(!validEntry(e))return false;result=e;return true;
}
inline bool mergeSession(Entry* list,unsigned& count,const Entry& e){
  unsigned i=0;while(i<count&&memcmp(list[i].peer,e.peer,32))++i;
  if(i==count){if(count==MAX_SESSIONS)return false;list[count++]=e;}
  else{char name[32];memcpy(name,list[i].name,32);list[i]=e;memcpy(list[i].name,name,32);}return true;
}
}
