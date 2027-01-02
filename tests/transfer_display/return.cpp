// SPDX-License-Identifier: MIT
#include "QuietReturn.h"
#include "Sessions.h"
#include "TransferClock.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>

namespace companion_ota {
enum class Screen { Home, Sending, Result };
static Screen screen=Screen::Sending;
static uint32_t now,frequency;
static uint32_t millis(){return now;}
static uint64_t transferNowMs(){return now;}
static TransferClock transfer_clock;
static QuietReturn quietReturn;
static bool leave_pending,upload_active;
static lora_sender::Session session;
static struct Sender {
  enum class State { Complete, Failed, Cancelled };
  State value=State::Complete;
  State state() const {return value;}
  bool active() const {return false;}
  const char* error() const {return "failure";}
} sender;
static struct { void close(){} } image;
static struct { bool usb=false; bool exported() const{return usb;} } storage;
static struct {
  bool up=false,available=true;
  unsigned attempts=0;
  void begin(uint32_t hz){assert(hz==915500000); ++attempts; up=available;}
  bool listening() const {return up;}
} transport;
static void message(const char*){}
static uint8_t packet[40]={'L','O',1,0x81};
static bool arrived=false;
static void discovery() {
  uint8_t id[8];
  uint32_t board;
  if(arrived && readBeacon(packet,sizeof(packet),frequency,board,id)) quietReturn.heard(now);
  arrived=false;
}
#include "AfterTransfer.inc"
static void test() {
  session.frequency=915500000;
  for(int i=0;i<4;i++){
    packet[i+4]=uint8_t(4631u>>(8*i));
    packet[i+8]=uint8_t(session.frequency>>(8*i));
  }
  for(auto reason:{Sender::State::Failed,Sender::State::Cancelled}){
    sender.value=reason;finishDirect();now+=31000;
    assert(!automaticReturn() && !transport.attempts);
  }
  sender.value=Sender::State::Complete;
  now=UINT32_MAX-15000;
  finishDirect();
  assert(screen==Screen::Result && transport.attempts==1);
  now+=29999;assert(!automaticReturn());
  ++now;arrived=true;assert(!automaticReturn()); // beacon exactly at deadline
  now+=20000;arrived=true;assert(!automaticReturn());
  now+=29999;assert(!automaticReturn());
  packet[8]^=1;arrived=true;++now;
  assert(automaticReturn()); // beacon on another frequency does not count
  transport.available=false;finishDirect();now+=40000;
  assert(!automaticReturn());
  transport.available=true;now+=1000;assert(!automaticReturn());
  now+=29999;assert(!automaticReturn());++now;assert(automaticReturn());
  for(int i=0;i<4;++i){
    finishDirect();now+=30001;
    upload_active=i==0;storage.usb=i==1;leave_pending=i==2;
    if(i==3)screen=Screen::Home;
    assert(!automaticReturn() && !quietReturn.active());
    upload_active=storage.usb=leave_pending=false;
  }
  puts("PASS success, silence, beacon deadline, wrap, RX recovery, cancellation and user actions");
}
}
int main(){companion_ota::test();}
