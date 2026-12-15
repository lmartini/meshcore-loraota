// SPDX-License-Identifier: MIT
#pragma once
#include "Sessions.h"
#include <string.h>
#include <stdio.h>
namespace companion_ota {
// FIFO by first insertion. Array order is already persisted, so eviction order
// survives reboot without changing Entry or the on-flash settings format.
// The caller supplies a validated capture and count <= MAX_SESSIONS.
inline unsigned storeCapturedSession(Entry* entries,unsigned& count,const Entry& entry,
                                     char* replaced,size_t capacity) {
  if(capacity)replaced[0]=0;
  unsigned index=0;
  while(index<count&&memcmp(entries[index].peer,entry.peer,32))++index;
  if(index==count) {
    if(count==MAX_SESSIONS) {
      if(capacity)snprintf(replaced,capacity,"%.31s",entries[0].name[0]?entries[0].name:"(unnamed)");
      memmove(entries,entries+1,(count-1)*sizeof(Entry));
      index=count-1;
    } else ++count;
  }
  entries[index]=entry;
  return index;
}
}
