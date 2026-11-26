// SPDX-License-Identifier: MIT
#pragma once
#ifdef MESHCORE_NRF_CLI_OTA
#include "Storage.h"
#include "../lora_ota/Sessions.h"
namespace companion_ota {
// Two verified generations in private InternalFS, never exported over MSC.
class CliSettings {
  struct Record {
    uint32_t magic,version,generation,length;
    Entry entries[MAX_SESSIONS];
    uint8_t fsk,reserved[3];
    uint32_t checksum;
  } current_{};
  unsigned slot_=0;bool valid_=false;
  static uint32_t checksum(const Record& r);
  static bool read(unsigned slot,Record& r);
  bool save(Record& next);
public:
  bool begin(const char*,bool);
  bool getBool(const char*,bool fallback)const{return valid_?current_.fsk!=0:fallback;}
  size_t getBytesLength(const char*)const{return valid_?sizeof(current_.entries):0;}
  size_t getBytes(const char*,void* out,size_t n)const;
  size_t putBytes(const char*,const void* data,size_t n);
  size_t putBool(const char*,bool value);
};
}
#endif
