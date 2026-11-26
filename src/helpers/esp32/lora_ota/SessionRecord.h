// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace esp32_lora_ota {
struct SessionRecord {
  uint32_t magic, origin, frequency, seconds, recovery;
  uint8_t key[16];
  uint32_t crc;
};
static_assert(sizeof(SessionRecord)==40, "Persistent record layout changed");
inline uint32_t recordCRC(const SessionRecord& r) {
  uint32_t crc=~0u;
  const uint8_t* p=reinterpret_cast<const uint8_t*>(&r);
  for(size_t i=0;i<offsetof(SessionRecord,crc);++i) {
    crc^=p[i]; for(unsigned j=0;j<8;++j)crc=(crc>>1)^((0u-(crc&1u))&0xedb88320u);
  }
  return ~crc;
}
inline bool validRecord(const SessionRecord& r) {
  uint8_t any=0;for(uint8_t b:r.key)any|=b;
  return r.magic==0x31523353u && (r.origin==0x10000 || r.origin==0x340000) &&
    r.frequency>=863000000 && r.frequency<=928000000 &&
    r.seconds>=10 && r.seconds<=3600 && r.recovery<=1 && any && r.crc==recordCRC(r);
}
}
