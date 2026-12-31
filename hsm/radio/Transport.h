#pragma once
#include "../core/Transfer.h"
#include "Ownership.h"
#include <ChaChaPoly.h>
#include <SHA256.h>
#include <HKDF.h>

extern RADIO_CLASS radio;

namespace hsm { namespace live {
// Each reservation uses fresh keys from the companion. The two adjacent
// endpoints receive their link key over separate MeshCore admin sessions.
class Link : public Protection {
  uint8_t secret[32]{};
  bool right=false;
public:
  Channel state;
  void clearKey() { ::clean(secret,sizeof(secret)); state=Channel(); }
  void provision(const Manifest& m,bool downstream,const uint8_t* key,
                 const uint8_t* here,const uint8_t* peer) {
    right=downstream;
    uint8_t info[68]{};
    memcpy(info,"HSM-LAB2",8);
    put(info+8,m.id,4); put(info+64,m.length,4); put(info+14,m.seconds,2);
    info[13]=m.continuous; info[12]=m.stream; info[16]=m.hops; info[17]=m.pos-!right; info[18]=m.mode; info[19]=m.reverse;
    for (unsigned i=0;i<3;i++) put(info+20+4*i,m.hz[i],4);
    memcpy(info+32,right ? here : peer,16);
    memcpy(info+48,right ? peer : here,16);
    hkdf<SHA256>(secret,32,key,32,m.digest,32,info,sizeof(info));
    state=Channel(); state.next=1; state.limit=UINT64_MAX;
  }
  bool crypt(bool seal,uint8_t* h,unsigned size) override {
    uint8_t iv[12]{};
    iv[3]=seal==right;
    memcpy(iv+4,h+8,8);
    ChaChaPoly cipher;
    if (!cipher.setKey(secret,32) || !cipher.setIV(iv,sizeof(iv))) return false;
    cipher.addAuthData(h,20);
    uint8_t* b=h+20;
    if (seal) { cipher.encrypt(b,b,size); cipher.computeTag(b+size,16); return true; }
    cipher.decrypt(b,b,size);
    return cipher.checkTag(b+size,16);
  }
};

inline bool verifyObject(const uint8_t* data,unsigned len,const uint8_t* expected) {
  SHA256 hash;
  uint8_t actual[32];
  hash.update(data,len); hash.finalize(actual,sizeof(actual));
  return !memcmp(actual,expected,32);
}

// ISR records only the time. SPI work, AEAD and queue updates stay in loop().
static volatile uint32_t irqAt;
static volatile bool irq;
static
#ifdef ESP32
IRAM_ATTR
#endif
void doneIRQ() { irqAt=millis(); irq=true; }

class Transport {
  float freq=0,bw=0;
  unsigned sf=0,cr=0,preamble=0;
  bool transmitting=false,receiving=false;
  // Hash newly contiguous bytes only. Never hash a full firmware image in
  // the last packet's turnaround interval.
  SHA256 digest;
  unsigned hashed=0;
  void consume(Node& node) {
    unsigned n=node.storedBytes();
    while (n>hashed) {
      unsigned at=node.m.stream ? hashed%node.ringSize : hashed;
      unsigned take=node.m.stream ? std::min(n-hashed,node.ringSize-at) : n-hashed;
      digest.update(node.buffer()+at,take);
      hashed+=take;
    }
  }
  Packet pkt;
  Frame frame;
  Event current;
  bool sent=false,received=false;
  uint32_t lastBeacon=0;
  void idle() {
    if (transmitting) { radio.finishTransmit(); board.onAfterTransmit(); }
    transmitting=receiving=false;
  }
  bool setup(const Event& e,unsigned me) {
    if (transmitting) return false;
    receiving=false; sent=received=false;
    if (radio.standby()!=0) return false;
    if (!e.involved(me)) return true;
    const auto& profile=Profiles[e.level];
    if (radio.setFrequency(e.hz/1000000.0f)!=0 ||
        radio.setBandwidth(profile.bandwidthHz/1000.0f)!=0 ||
        radio.setSpreadingFactor(profile.sf)!=0 ||
        radio.clearIrqFlags(RADIOLIB_SX126X_IRQ_ALL)!=0) return false;
    irq=false;
    if (e.to==me) {
      if (radio.startReceive()!=0) return false;
      receiving=true;
    }
    return true;
  }
  static unsigned airtime(unsigned bytes) {
    return (radio.getTimeOnAir(bytes)+999)/1000;
  }
public:
  Link adjacent[2];
  bool detached=false,locked=false;
  unsigned bad=0,missed=0,txMs=0;
  int rssi=0,snr=0,offset=0;
  uint32_t epoch=0;
  unsigned directRemaining(uint32_t now) const {
    if (current.stage!=Direct || now-epoch>=current.end) return 0;
    return current.end-(now-epoch);
  }
  bool enter(Node& n,uint32_t at) {
    freq=radio.freqMHz; bw=radio.bandwidthKhz; sf=radio.spreadingFactor;
    cr=radio.codingRate+4; preamble=radio.preambleLengthLoRa;
    detached=true;
    radio.setPacketReceivedAction(doneIRQ);
    if (radio.setCodingRate(5)!=0 || radio.setPreambleLength(12)!=0) return false;
    epoch=at; current=Event();
    locked=!n.m.pos || n.period;
    lastBeacon=0;
    if (!locked) {
      current=Timeline::wave(n.m,Offer,0,(n.m.pos-1)*Wave);
      return setup(current,n.m.pos);
    }
    return true;
  }
  bool restore() {
    if (!detached) return true;
    idle(); radio.clearPacketReceivedAction();
    if (radio.standby()!=0 || radio.setFrequency(freq)!=0 ||
        radio.setBandwidth(bw)!=0 || radio.setSpreadingFactor(sf)!=0 ||
        radio.setCodingRate(cr)!=0 || radio.setPreambleLength(preamble)!=0 ||
        radio.clearIrqFlags(RADIOLIB_SX126X_IRQ_ALL)!=0 || !radio_driver.hsmResume()) return false;
    detached=false;
    return true;
  }
  // A missing lock suppresses all slot transmissions. A late tick cannot
  // borrow time from the return packet or extend a service boundary.
  bool tick(Node& n,uint32_t now) {
    unsigned me=n.m.pos;
    if (irq) {
      uint32_t stamp=irqAt; irq=false;
      const uint32_t flags=radio.getIrqFlags();
      if (transmitting && (flags&RADIOLIB_SX126X_IRQ_TX_DONE)) idle();
      else if (receiving && (flags&RADIOLIB_SX126X_IRQ_RX_DONE)) {
        receiving=false;
        pkt.size=radio.getPacketLength();
        if (pkt.size>=36 && pkt.size<=sizeof(pkt.bytes) && radio.readData(pkt.bytes,pkt.size)==0) {
          Link& link=adjacent[current.from>me];
          int32_t delta=int32_t(stamp-epoch)-int32_t(current.start+Lead+airtime(pkt.size)+1);
          bool timing=current.stage==Offer || current.stage==Beacon;
          if ((!locked || (delta>=-12 && delta<=12)) &&
              link.state.decode(pkt,frame,link,n.m.id,current.link+1,uint8_t(n.period%255+1)) &&
              n.receive(current,frame,[&](const uint8_t*,unsigned,const uint8_t* expected) {
                uint8_t actual[32];
                consume(n);
                digest.finalize(actual,sizeof(actual));
                return !memcmp(actual,expected,32);
              })) {
            if (!n.verified) consume(n);
            received=true;
            rssi=int(radio.getRSSI()); snr=int(radio.getSNR());
            if (timing) {
              if (!locked) epoch+=delta;
              else { offset=delta; epoch+=std::max(-2,std::min(2,int(delta))); }
              locked=true; lastBeacon=stamp;
            }
          }
        }
        if (!received) {
          ++bad;
          if (radio.standby()!=0 || radio.startReceive()!=0) return false;
          receiving=true;
        }
      }
    }
    if (!locked || int32_t(now-epoch)<0) return true;
    unsigned t=now-epoch;
    Event e=n.timeline.at(n.m,n.period,t);
    if (e.start!=current.start || e.stage!=current.stage || e.end!=current.end) {
      n.finish(current);
      if (current.stage<=BeginPath && current.to==me && !received) return false;
      // Never regenerate a missing parent reference, or send on an
      // incomplete reverse START path. The next reservation starts afresh.
      if (current.stage==Beacon && current.to==me && !received) { ++missed; return false; }
      if (!setup(e,me)) return false;
      current=e;
    }
    if (n.failed || (t>=n.timeline.controlEnd(n.m,n.period) && !n.active())) return false;
    if (e.stage==Home || (n.complete && t>=n.timeline.controlEnd(n.m,n.period))) return true;
    if (e.involved(me) && e.from==me && !sent && t>=e.start+Lead) {
      sent=true;
      if (me && (!lastBeacon || uint32_t(now-lastBeacon)>=9000)) return false;
      if (t>e.start+Lead+4) { ++missed; return e.stage>BeginPath; }
      frame=Frame();
      if (!n.build(e,frame)) return e.stage>BeginPath;
      Link& link=adjacent[e.to>me];
      if (!link.state.encode(frame,pkt,link)) return false;
      unsigned air=airtime(pkt.size);
      if (!air || millis()-epoch+air+6>=e.end) return false;
      board.onBeforeTransmit();
      irq=false;
      if (radio.startTransmit(pkt.bytes,pkt.size)!=0) { board.onAfterTransmit(); return false; }
      transmitting=true; txMs+=air;
    }
    return true;
  }
};
} }
