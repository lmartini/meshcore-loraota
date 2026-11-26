// SPDX-License-Identifier: MIT
#pragma once
#include "../../simple_sensor/lora_sender/Protocol.h"
#include <stdint.h>
#include <stddef.h>
namespace companion_ota {
constexpr unsigned MAX_SESSIONS=8;
struct Entry {
  uint8_t peer[32];
  char name[32];
  lora_sender::Session session;
};
struct Pending {
  uint8_t peer[32];
  char prefix[4];
  uint32_t frequency, seconds, since;
  bool active=false;
};
bool parseFrequency(const char* text,uint32_t& hz);
bool parseArm(const char* text,uint32_t& hz,uint32_t& seconds,char prefix[4]);
bool track(Pending& pending,const uint8_t peer[32],const char* text,uint32_t now);
bool capture(Pending& pending,const uint8_t peer[32],const char* name,const char* text,uint32_t now,Entry& entry);
void sessionId(const uint8_t key[16],uint8_t id[8]);
bool readBeacon(const uint8_t* packet,size_t size,uint32_t tuned,uint32_t& board,uint8_t id[8]);
bool verifyBeacon(const uint8_t* packet,size_t size,const lora_sender::Session& session);
bool validEntry(const Entry& entry);
}
