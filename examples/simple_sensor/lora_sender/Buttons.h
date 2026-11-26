// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
namespace lora_sender {
class Button {
public:
  enum Event { None, Short, Long };
  Event update(bool down,uint32_t now) {
    if(!initialized_) { raw_=stable_=down; changed_=pressed_=now; initialized_=true; armed_=!down; return None; }
    if(down!=raw_) { raw_=down; changed_=now; }
    if(stable_!=raw_&&uint32_t(now-changed_)>=30) {
      stable_=raw_;
      if(stable_) { pressed_=now; long_sent_=false; }
      else { bool press=armed_&&!long_sent_; armed_=true; if(press) return Short; }
    }
    if(stable_&&armed_&&!long_sent_&&uint32_t(now-pressed_)>=2000) {
      long_sent_=true; return Long;
    }
    return None;
  }
private:
  bool initialized_=false,raw_=false,stable_=false,long_sent_=false,armed_=false;
  uint32_t changed_=0,pressed_=0;
};
}
