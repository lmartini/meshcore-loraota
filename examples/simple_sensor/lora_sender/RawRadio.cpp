#ifdef MESHCORE_LORA_OTA_SENDER
// SPDX-License-Identifier: MIT
#include "RawRadio.h"
namespace lora_sender {
#define RADIO_CHECK(call) do { if((call)!=RADIOLIB_ERR_NONE) return false; } while(0)
bool RawRadio::begin(uint32_t frequency) {
  ready_=false; spi_.begin(9,11,10,8);
#ifdef HELTEC_E290_2W
  // This legacy sender owns a plain SX1262, not the guarded CustomSX1262.
  radio_.setRfSwitchPins(SX126X_RXEN, RADIOLIB_NC);
  RADIO_CHECK(radio_.begin(frequency/1000000.0f,500.0f,5,5,0x12,8,12,1.8f,false));
  RADIO_CHECK(radio_.setOutputPower(8,false));
#else
  RADIO_CHECK(radio_.begin(frequency/1000000.0f,500.0f,5,5,0x12,22,12,1.8f,false));
#endif
  RADIO_CHECK(radio_.setDio2AsRfSwitch(true));
  RADIO_CHECK(radio_.setCurrentLimit(140));
  RADIO_CHECK(radio_.setCRC(2));
  RADIO_CHECK(radio_.explicitHeader());
  RADIO_CHECK(radio_.invertIQ(false));
  RADIO_CHECK(radio_.forceLDRO(false));
  RADIO_CHECK(radio_.setRxBoostedGainMode(true));
  ready_=true; return true;
}
bool RawRadio::send(const uint8_t* data,size_t length) {
  if(!ready_) return false;
  RADIO_CHECK(radio_.standby()); RADIO_CHECK(radio_.startTransmit(data,length));
  uint32_t started=millis();
  // Fast TX_DONE polling keeps RX turnaround short for SF5/BW500 ACK preambles.
  while(!digitalRead(14)) {
    if(uint32_t(millis()-started)>1000) { radio_.finishTransmit(); return false; }
    delayMicroseconds(20);
  }
  RADIO_CHECK(radio_.finishTransmit()); RADIO_CHECK(radio_.startReceive()); return true;
}
int RawRadio::receive(uint8_t* data,size_t capacity) {
  if(!ready_) return -1;
  if(!digitalRead(14)) return 0;
  size_t n=radio_.getPacketLength(); int16_t result=RADIOLIB_ERR_NONE;
  if(n&&n<=capacity) result=radio_.readData(data,n); else radio_.standby();
  if(radio_.startReceive()!=RADIOLIB_ERR_NONE) return -1;
  return n&&n<=capacity&&result==RADIOLIB_ERR_NONE?int(n):0;
}
}

#endif // MESHCORE_LORA_OTA_SENDER
