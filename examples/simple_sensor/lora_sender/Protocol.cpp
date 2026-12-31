#if defined(MESHCORE_LORA_OTA_SENDER) || defined(MESHCORE_LORA_OTA_COMPANION) || defined(MESHCORE_ESP32_LORA_OTA) || defined(HSM_REPEATER)
// SPDX-License-Identifier: MIT
#include "Protocol.h"
#include "sha256/sha256.h"
#include <string.h>
namespace lora_sender {
static uint32_t get32(const uint8_t* p) {
  return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
}
static void put32(uint8_t* p,uint32_t v) { for(unsigned i=0;i<4;++i) p[i]=uint8_t(v>>(8*i)); }
static int hex(char c) {
  if(c>='0'&&c<='9') return c-'0';
  if(c>='a'&&c<='f') return c-'a'+10;
  if(c>='A'&&c<='F') return c-'A'+10;
  return -1;
}
bool parseSession(const char* text,Session& session) {
  if(strncmp(text,"session ",8)) return false;
  const char* p=text+8;
  uint32_t mhz=0,fraction=0,scale=1000000; unsigned digits=0;
  while(*p>='0'&&*p<='9') { if(++digits>3) return false; mhz=mhz*10+(*p++-'0'); }
  if(!digits) return false;
  if(*p=='.') {
    ++p; digits=0;
    while(*p>='0'&&*p<='9') {
      if(++digits>6) return false;
      scale/=10; fraction+=(*p++-'0')*scale;
    }
    if(!digits) return false;
  }
  if(*p++!=' ') return false;
  Session candidate{}; candidate.frequency=mhz*1000000+fraction;
  if(candidate.frequency<863000000 || candidate.frequency>928000000) return false;
  uint8_t any=0;
  for(unsigned i=0;i<16;++i) {
    if(!p[0]||!p[1]) return false;
    int a=hex(*p++),b=hex(*p++); if(a<0||b<0) return false;
    candidate.key[i]=uint8_t((a<<4)|b); any|=candidate.key[i];
  }
  while(*p=='\r'||*p=='\n'||*p==' ') ++p;
  if(*p||!any) return false;
  session=candidate; return true;
}
void hmac(const uint8_t key[16],const uint8_t* data,size_t length,uint8_t out[32]) {
  uint8_t pad[64],inner[32]; SHA256_CTX sha;
  memset(pad,0x36,sizeof(pad)); for(unsigned i=0;i<16;++i) pad[i]^=key[i];
  sha256_init(&sha); sha256_update(&sha,pad,sizeof(pad));
  sha256_update(&sha,data,length); sha256_final(&sha,inner);
  memset(pad,0x5c,sizeof(pad)); for(unsigned i=0;i<16;++i) pad[i]^=key[i];
  sha256_init(&sha); sha256_update(&sha,pad,sizeof(pad));
  sha256_update(&sha,inner,sizeof(inner)); sha256_final(&sha,out);
}
size_t makeFrame(uint8_t type,uint32_t transfer,uint32_t offset,const uint8_t* data,
                 size_t length,const uint8_t key[16],uint8_t* out) {
  if(length>CHUNK||!transfer) return 0;
  out[0]='L'; out[1]='O'; out[2]=1; out[3]=type;
  put32(out+4,transfer); put32(out+8,offset);
  if(length) memcpy(out+12,data,length);
  uint8_t tag[32]; hmac(key,out,12+length,tag);
  memcpy(out+12+length,tag,16); return 28+length;
}
bool inspectImage(ImageReader& image,ImageInfo& info,const char*& error) {
  uint32_t size=image.size();
  if(size<CHUNK||size>MAX_IMAGE_SIZE) { error="Wrong image size"; return false; }
#ifdef MESHCORE_NRF_CLI_OTA
  // Verification runs below the USB/BLE CLI dispatcher on a 4 KB task stack.
  // The rolling marker window already handles arbitrary read boundaries.
  uint8_t block[256];
#else
  uint8_t block[1024];
#endif
  if(!image.read(0,block,36)) { error="Image read failed"; return false; }
  uint32_t sp=get32(block),pc=get32(block+4);
  const bool esp=esp32ImageHeader(block,36);
  if(!esp&&(sp<=0x20006000||sp>MAILBOX||(sp&7)||!(pc&1))) {
    error="Not an OTA application BIN"; return false;
  }
  SHA256_CTX sha; sha256_init(&sha);
  uint32_t markers=0,board=0,used=0; uint8_t window[32]{};
  for(uint32_t offset=0;offset<size;) {
    size_t n=size-offset; if(n>sizeof(block)) n=sizeof(block);
    if(!image.read(offset,block,n)) { error="Image read failed"; return false; }
    sha256_update(&sha,block,n);
    for(size_t i=0;i<n;++i) {
      if(used<32) window[used++]=block[i];
      else { memmove(window,window+1,31); window[31]=block[i]; }
      uint32_t end=offset+uint32_t(i)+1;
      if(used==32&&!(end&3)&&!memcmp(window,"MeshCoreLoRaOTA1",16)) {
        uint32_t b=get32(window+20);
        // The ESP32 receiver contains this scanner too. Its ordinary magic
        // string is not a structured ABI-1 marker.
        if(get32(window+16)!=1) continue;
        if(!appStart(b)||get32(window+24)!=appStart(b)||get32(window+28)!=0) {
          error="Unsupported OTA marker"; return false;
        }
        ++markers; board=b;
      }
    }
    offset+=n;
  }
  if(markers!=1) { error="Missing/duplicate OTA marker"; return false; }
  const uint32_t start=appStart(board);
  if(size>maxImageSize(board)||esp!=isESP32Board(board)||
     (!esp&&((pc&~1u)<start+8||(pc&~1u)>=start+size))) {
    error="Wrong board image layout"; return false;
  }
  info.board=board; info.size=size; sha256_final(&sha,info.sha); error=""; return true;
}
bool Sender::begin(ImageReader& image,const ImageInfo& info,const Session& session,uint32_t transfer) {
  uint8_t any=0; for(uint8_t v:session.key) any|=v;
  if(active()||!transfer||!any||info.size!=image.size()||info.size<CHUNK||info.size>maxImageSize(info.board)||
     !appStart(info.board)||session.frequency<863000000||session.frequency>928000000) return false;
  probes_=0;config_id_=link_at_=0;clean_=0;retry_events_=0;level_=target_=link_phase_=0;progress_clock_started_=begin_recovery_=false;progress_at_=0;ceiling_=3;packet_retried_=false;fast_start_done_=false;
  image_=&image; info_=info; session_=session; transfer_=transfer;
  offset_=retries_=0; attempts_=0; waiting_=data_sent_=false; error_=""; state_=State::Begin;
  return true;
}
void Sender::fail(const char* error) { error_=error; state_=State::Failed; waiting_=false;link_phase_=0; }
void Sender::cancel() { if(active()) { state_=State::Cancelled; waiting_=false;link_phase_=0; error_="Cancelled"; } }
// E290 policy only: bootloader receives the raw SF/BW/CR values.
static const uint8_t speeds[4][3]={{7,5,1},{6,5,1},{5,5,1},{5,6,1}};
void Sender::recoverLink(Transport& radio) {
  // Recovery count alone says nothing about a progressing transfer.
  // tick() enforces a separate deadline based only on durable DATA progress.
  if(state_==State::Begin)begin_recovery_=true;
  // If a CONFIG ACK was lost, the receiver may already be at target_.
  // Skip that uncertain/failed speed on recovery. A BEGIN timeout does not
  // establish that any faster speed has failed.
  if(state_!=State::Begin) {
    const uint8_t failed=link_phase_==1||link_phase_==2?target_:level_;
    ceiling_=failed?failed-1:0;
  }
  clean_=0;retry_events_=0;waiting_=false;fast_start_done_=false;recovery_delay_=12000;
  link_phase_=3;link_at_=radio.now();
}
void Sender::changeSpeed(Transport& radio,uint8_t level) {
  uint8_t frame[FRAME_MAX];target_=level;
  if(++config_id_==0){fail("Control ID exhausted");return;}
  uint8_t parameters[10];
  if(level==4){put32(parameters,300000);put32(parameters+4,75000);parameters[8]=0x09;parameters[9]=0x09;}
  size_t n=makeFrame(level==4?CONFIG_FSK:CONFIG,transfer_,config_id_,level==4?parameters:speeds[level],level==4?10:3,session_.key,frame);
  link_phase_=1; // a failed local TX may still have reached the receiver
  if(!radio.send(frame,n)){recoverLink(radio);return;}
  waiting_=false;link_phase_=1;link_at_=radio.now();clean_=0;retry_events_=0;
}
void Sender::tick(Transport& radio) {
  if(!active()) return;
  if(radio.adaptive()) {
    if(!progress_clock_started_){progress_clock_started_=true;progress_at_=radio.now();}
    if(uint32_t(radio.now()-progress_at_)>=NO_PROGRESS_MS){fail("No firmware progress for 120s");return;}
  }
  uint8_t packet[FRAME_MAX],payload[CHUNK];
  if(link_phase_==3) {
    // Remain silent long enough for the updated receiver's 10-second fallback (2-second margin).
    if(uint32_t(radio.now()-link_at_)<recovery_delay_)return;
    if(!radio.configure(7,5,1)){
      // Retry local initialization without extending the progress deadline.
      recovery_delay_=2000;link_at_=radio.now();return;
    }
    level_=0;link_phase_=0;attempts_=0;packet_retried_=false;return;
  }
  if(link_phase_==1) {
    int n=radio.receive(packet,sizeof(packet));
    if(n==29&&packet[0]=='L'&&packet[1]=='O'&&packet[2]==1&&packet[3]==CONFIG_ACK&&
       get32(packet+4)==transfer_&&get32(packet+8)==config_id_&&packet[12]==READY) {
      uint8_t tag[32],diff=0;hmac(session_.key,packet,13,tag);
      for(unsigned i=0;i<16;++i)diff|=tag[i]^packet[13+i];
      if(!diff){link_phase_=2;link_at_=radio.now();}
    }
    if(link_phase_==1&&uint32_t(radio.now()-link_at_)>=2000)recoverLink(radio);
    return;
  }
  if(link_phase_==2) {
    if(uint32_t(radio.now()-link_at_)<500)return;
    if(!(target_==4?radio.configureFSK():radio.configure(speeds[target_][0],speeds[target_][1],speeds[target_][2]))){recoverLink(radio);return;}
    level_=target_;link_phase_=target_==4?4:0;probes_=0;waiting_=false;attempts_=0;packet_retried_=false;return;
  }
  if(link_phase_==4) {
    // Authenticate three round-trip probes before sending image bytes in FSK.
    if(!waiting_) {
      size_t n=makeFrame(STATUS,transfer_,offset_,nullptr,0,session_.key,packet);
      if(!radio.send(packet,n)){recoverLink(radio);return;}
      sent_at_=radio.now();waiting_=true;return;
    }
    int n=radio.receive(packet,sizeof(packet));
    if(n==29&&packet[0]=='L'&&packet[1]=='O'&&packet[2]==1&&packet[3]==ACK&&
       get32(packet+4)==transfer_&&get32(packet+8)==offset_&&packet[12]<=WRITTEN) {
      uint8_t tag[32],diff=0;hmac(session_.key,packet,13,tag);
      for(unsigned i=0;i<16;++i)diff|=tag[i]^packet[13+i];
      if(!diff){waiting_=false;if(++probes_==3){link_phase_=0;clean_=0;}return;}
    }
    if(n<0||uint32_t(radio.now()-sent_at_)>=1000){++retries_;recoverLink(radio);}
    return;
  }
  if(radio.adaptive()&&!waiting_&&state_==State::Data) {
    if(retry_events_>=5&&level_>0){ceiling_=level_-1;changeSpeed(radio,level_-1);return;}
    // After the first durable block (or recovery), select the fastest remaining
    // candidate. Later LoRa upshifts require 20 clean DATA acknowledgements;
    // entry or re-entry into GFSK requires 50 at SF5/BW500.
    if(!fast_start_done_ && offset_>0) {
      fast_start_done_=true;
      if(level_<ceiling_){changeSpeed(radio,ceiling_);return;}
    }
    const unsigned upshift_clean_packets=level_==3?50u:20u;
    if(clean_>=upshift_clean_packets&&level_<(allow_fsk_?4:3)){changeSpeed(radio,level_+1);return;}
  }
  if(waiting_) {
    int n=radio.receive(packet,sizeof(packet));
    if(n<0) { if(radio.adaptive())recoverLink(radio);else fail("Radio receive failed"); return; }
    if(n==29&&packet[0]=='L'&&packet[1]=='O'&&packet[2]==1&&packet[3]==ACK&&get32(packet+4)==transfer_) {
      uint8_t tag[32],diff=0; hmac(session_.key,packet,13,tag);
      for(unsigned i=0;i<16;++i) diff|=tag[i]^packet[13+i];
      if(!diff) {
        uint8_t status=packet[12]; uint32_t next=get32(packet+8);
        if(status==BAD_STATE) { fail("Receiver state error; retry"); return; }
        if(status==BAD_IMAGE) { fail("Receiver rejected image"); return; }
        if(status==IO_ERROR) { fail("Receiver flash error"); return; }
        const uint32_t previous_offset=offset_;
        const bool data_ack=state_==State::Data;
        bool accepted=false;
        if(state_==State::Begin&&(status==READY||status==WRITTEN||status==DONE)&&
           next<=info_.size&&(next==info_.size||next%CHUNK==0)) {
          offset_=next; state_=next==info_.size?State::End:State::Data; accepted=true;
        } else if(state_==State::Data&&status==WRITTEN&&
                  next==offset_+((info_.size-offset_<CHUNK)?info_.size-offset_:CHUNK)) {
          offset_=next; if(next==info_.size) state_=State::End; accepted=true;
        } else if(state_==State::End&&status==DONE&&next==info_.size) {
          state_=State::Complete; accepted=true;
        }
        if(accepted) {
          if(offset_>previous_offset)progress_at_=radio.now();
          if(packet_retried_)clean_=0;else if(data_ack&&clean_<50)++clean_;
          packet_retried_=false;waiting_=false;attempts_=0;return;
        }
      }
    }
    if(uint32_t(radio.now()-sent_at_)<1000) return;
    waiting_=false;
    if(radio.adaptive()&&state_==State::Begin&&attempts_>=2&&!begin_recovery_){recoverLink(radio);return;}
    if(attempts_>=10) { if(radio.adaptive()){recoverLink(radio);return;} fail("ACK timeout: key/range/target"); return; }
    ++retries_;if(retry_events_<255)++retry_events_;packet_retried_=true;clean_=0; return; // status refresh only between RX attempts
  }
  uint8_t type; size_t n=0;
  if(state_==State::Begin) {
    type=BEGIN; put32(payload,info_.board); put32(payload+4,appStart(info_.board));
    put32(payload+8,info_.size); memcpy(payload+12,info_.sha,32); n=44;
  } else if(state_==State::Data) {
    type=DATA; n=info_.size-offset_; if(n>CHUNK) n=CHUNK;
    if(!image_->read(offset_,payload,n)) { fail("Image read failed"); return; }
    data_sent_=true; // first DATA may be accepted even if its ACK is lost
  } else type=END;
  size_t length=makeFrame(type,transfer_,state_==State::Begin?0:offset_,payload,n,session_.key,packet);
  if(!radio.send(packet,length)) { if(radio.adaptive())recoverLink(radio);else fail("Radio transmit failed"); return; }
  ++attempts_; sent_at_=radio.now(); waiting_=true;
}
}

#endif // MESHCORE_LORA_OTA_SENDER
