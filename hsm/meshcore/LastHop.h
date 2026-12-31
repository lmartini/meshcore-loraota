#pragma once
#include "../../examples/simple_sensor/lora_sender/Protocol.h"

namespace hsm { namespace live {
// The mesh and LoRaOTA use the private LoRa sync word, explicit headers and
// normal IQ. Retain the site's transmit power, RF switch and PA drive limits.
class LastRadio : public lora_sender::Transport {
  uint8_t sf=7,bw=5;
  uint32_t until=0;
public:
  void reset() { sf=7; bw=5; }
  // Transport already owns the detached radio, CR 4/5 and preamble 12.
  bool enter(uint32_t hz,uint32_t deadline) {
    until=deadline;
    return !radio.standby() && !radio.setFrequency(hz/1000000.0f) &&
           !radio.clearIrqFlags(RADIOLIB_SX126X_IRQ_ALL) && configure(sf,bw,1);
  }
  bool adaptive() const override { return true; }
  bool configure(uint8_t spread,uint8_t width,uint8_t rate) override {
    sf=spread; bw=width;
    return spread>=5 && spread<=7 && (width==5 || width==6) && rate==1 &&
           !radio.standby() && !radio.setSpreadingFactor(spread) &&
           !radio.setBandwidth(width==5 ? 250.0f : 500.0f) &&
           !radio.setCodingRate(5) && !radio.SX1262::startReceive();
  }
  bool send(const uint8_t* bytes,size_t n) override {
    if (radio.standby()!=0 || int32_t(until-millis())<int32_t(radio.getTimeOnAir(n)/1000+15)) return false;
    board.onBeforeTransmit();
    bool ok=radio.startTransmit(bytes,n)==0;
    if (ok) {
      while (!digitalRead(P_LORA_DIO_1) && int32_t(until-millis())>10) delayMicroseconds(20);
      ok=(radio.getIrqFlags()&RADIOLIB_SX126X_IRQ_TX_DONE)!=0;
      ok=radio.finishTransmit()==0 && ok;
    }
    board.onAfterTransmit();
    return radio.SX1262::startReceive()==0 && ok;
  }
  int receive(uint8_t* bytes,size_t capacity) override {
    if (!digitalRead(P_LORA_DIO_1)) return 0;
    size_t n=radio.getPacketLength();
    bool ok=n && n<=capacity && !radio.readData(bytes,n);
    if (!ok) radio.standby();
    if (radio.SX1262::startReceive()!=0) return -1;
    return ok ? int(n) : 0;
  }
  uint32_t now() const override { return millis(); }
};

// One legacy session spans HSM reservations. The ring uses static RAM or PSRAM,
// never another image allocation. Its origin resets only at a durable,
// CHUNK-aligned boundary, with no unacknowledged bytes in flight.
class LastHop : public lora_sender::ImageReader {
  using State=lora_sender::Sender::State;
  LastRadio link;
  lora_sender::Sender sender;
  lora_sender::ImageInfo info{};
  Node* part=nullptr;
  SHA256 digest;
  uint32_t base=0,hashed=0,frequency=0,transfer=0,lastUse=0;
  uint8_t key[16]{};
  bool tuned=false,pinged=false,paused=false;
  const char* result="idle";
  unsigned sent=0,retries=0;

  uint32_t size() const override { return info.size; }
  bool read(uint32_t at,uint8_t* out,size_t n) override {
    if (!part || at<base || at-base!=part->retired || at>hashed ||
        at-base+n>part->storedBytes()) return false;
    part->readRing(at-base,out,n);
    // Retransmissions read the same bytes without extending either hash.
    if (at==hashed) {
      digest.update(out,n);
      hashed+=n;
      if (hashed==size()) {
        uint8_t actual[32];
        digest.finalize(actual,sizeof(actual));
        if (memcmp(actual,info.sha,32)) return false;
      }
    }
    return true;
  }
  bool available() const {
    uint32_t end=std::min<uint32_t>(size(),sender.offset()+lora_sender::CHUNK);
    if (end>base+part->storedBytes()) return false;
    // Withhold the final block of each reservation until the HSM digest
    // matches. The whole-image digest is also checked before final DATA.
    return end<base+part->m.length || part->verified;
  }
  bool keepAlive() {
    uint8_t frame[lora_sender::FRAME_MAX];
    size_t n=lora_sender::makeFrame(lora_sender::STATUS,transfer,sent,nullptr,0,key,frame);
    return link.send(frame,n);
  }
  void clear(const char* why) {
    result=why; part=nullptr; paused=tuned=false;
    sender=lora_sender::Sender();
    ::clean(key,sizeof(key));
    digest.reset();
  }
public:
  void status(char* out) const {
    snprintf(out,140,"OTA %s bytes=%u/%u retries=%u",result,sent,unsigned(size()),retries);
  }
  void expire(uint32_t now) {
    if (paused && now-lastUse>=10800000u) clear("expired");
  }
  void discard() { clear("cancelled"); }
  bool attached() const { return part!=nullptr; }
  bool append(Node& node,uint32_t at,const lora_sender::ImageInfo& image) {
    if (part || image.size<lora_sender::CHUNK || image.size>lora_sender::maxImageSize(image.board) ||
        at>=image.size || node.m.length>image.size-at ||
        (at+node.m.length!=image.size && node.m.length%lora_sender::CHUNK)) return false;
    if (node.m.continuous && (at || node.m.length!=image.size)) return false;
    if (at) {
      if (!paused || sent!=at || hashed!=at || image.size!=size() ||
          image.board!=info.board || memcmp(info.sha,image.sha,32) ||
          frequency!=node.m.hz[0] || !sender.resumeAfterIdle()) return false;
    } else {
      clear("staged");
      info=image; hashed=sent=retries=0;
    }
    link.reset(); base=at; part=&node; tuned=paused=false;
    return true;
  }
  bool arm(uint32_t id,const lora_sender::Session& session) {
    if (!part || base || id!=part->m.id || session.frequency!=part->m.hz[0] ||
        !sender.begin(*this,info,session,id)) return false;
    frequency=session.frequency; transfer=id;
    memcpy(key,session.key,sizeof(key));
    result="armed";
    return true;
  }
  bool armed() const { return part && sender.active(); }
  void finish(bool success) {
    if (!part) return;
    if (!success || !part->drained) clear("failed");
    else if (sent==size()) clear("done");
    else {
      part=nullptr; paused=true; lastUse=millis(); result="paused";
    }
  }
  bool tick(unsigned remaining) {
    if (!part || part->drained) return true;
    if (!remaining) { tuned=false; return true; }
    if (!tuned) {
      if ((!available() && !sender.waiting() && !sender.speedLevel()) || remaining<300) return true;
      if (!link.enter(frequency,millis()+remaining)) return false;
      tuned=true; pinged=false; result="sending";
      // A single STATUS every ten seconds races the receiver idle timer.
      // On a starved window refresh at both edges, with no ACK outstanding.
      if (!available() && !sender.waiting() && sender.speedLevel()) return keepAlive();
    }
    // Only an outstanding ACK/retune may run into the guard. A new
    // DATA exchange at SF7/BW250 needs room for a full packet and ACK.
    if (sender.waiting() || (remaining>=285 && available())) {
      sender.tick(link);
      sent=sender.offset(); retries=sender.retries();
      if (sent<base || sent-base>part->storedBytes() || sent>hashed) return false;
      part->retired=sent-base;
      if (!sender.active() && sender.state()!=State::Complete) return false;
      part->drained=part->verified && part->retired==part->m.length &&
                    (sent<size() ? !sender.waiting() : sender.state()==State::Complete);
    } else if (!pinged && remaining<=150 && remaining>=95 &&
               sender.state()==State::Data && sender.speedLevel()) {
      // Keep the negotiated profile alive across the next control sweep.
      // STATUS is an existing wire operation and never advances the offset.
      pinged=true;
      return keepAlive();
    }
    return true;
  }
};
} }
