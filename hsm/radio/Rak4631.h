#pragma once
#include "../meshcore/Commands.h"
#include "Ownership.h"

// target.cpp constructs the single transceiver used by radio_driver.
#include <helpers/RadioStartup.h>
extern RADIO_CLASS radio;

namespace hsm {
namespace survey {
class Rak4631 {
  float freq=0, bw=0;
  uint8_t sf=0;
  FILESYSTEM* fs=nullptr;
  Ownership* owner=nullptr;
  const uint8_t* identity=nullptr;
  static const char* path(int slot) { return slot ? "/hsm-b" : "/hsm-a"; }
public:
  void begin(FILESYSTEM* storage,const uint8_t* key,Ownership& gate) {
    fs=storage; identity=key; owner=&gate;
  }
  uint32_t now() const { return millis(); }
  unsigned jitter() const { return ::random(2001); }
  bool healthy() const {
#ifdef E290_REPEATER
    return e290_battery::hsmHealthy();
#elif defined(RUNTIME_BATTERY_PROTECTION) && defined(NRF52_POWER_MANAGEMENT) && !defined(ETHERNET_ENABLED)
    uint16_t mv=battery_guard.voltage();
    if ((!battery_guard.externalSource() || battery_guard.usingCPUFallback()) &&
        board.isExternalPowered()) return true;
    const bool external=battery_guard.externalSource() && !battery_guard.usingCPUFallback();
    return mv>=battery_guard.activeWarning() && mv<=(external ? 26000 : 5000);
#elif defined(SEEED_XIAO_S3) && !defined(PIN_VBAT_READ) && (defined(MESHCORE_ESP32_LORA_OTA) || defined(XIAO_S3_EXPANSION_OLED))
    // Same externally-powered, no-ADC exception as RadioStartup.
    return true;
#else
    // Avoid synchronous ADC reads in every radio slot. Use the startup floor.
    static uint32_t sampled=0;
    static bool valid=false, ok=false;
    if (!valid || millis()-sampled>=5000) {
      ok=board.getBattMilliVolts()>radio_startup::MIN_BATTERY_MV;
      sampled=millis(); valid=true;
    }
    return ok;
#endif
  }
  uint32_t home() const { return uint32_t(double(held ? freq : radio.freqMHz)*1000000.0+0.5); }
  bool available() const { return !held && radio_driver.hsmIdle(); }
  bool held=false;
  bool acquire() {
    // Scanner has already checked Dispatcher TX and the entire outbound queue.
    if (!available() || !owner->claim(now(),false,false,false)) return false;
    if (!radio_driver.hsmDetach()) { owner->restored(); return false; }
    freq=radio.freqMHz; bw=radio.bandwidthKhz; sf=radio.spreadingFactor;
    held=true;
    return true;
  }
  bool tune(uint32_t hz) {
    return held && allowed(hz) && radio.standby()==0 &&
           radio.setFrequency(hz/1000000.0f)==0 && radio.setBandwidth(500)==0 &&
           radio.setSpreadingFactor(5)==0 && radio.startReceive()==0;
  }
  bool sample(uint8_t& halfDb) {
    // Same GetRssiInst transaction as getRSSI(false), retaining SPI errors.
    return held && radio.getMod()->SPIreadStream(RADIOLIB_SX126X_CMD_GET_RSSI_INST,
                                                  &halfDb,1)==RADIOLIB_ERR_NONE;
  }
  bool restore() {
    if (!held) return true;
    // CR, sync word, preamble, gain, power and wrapper statistics are untouched.
    if (radio.standby()!=0 || radio.setFrequency(freq)!=0 || radio.setBandwidth(bw)!=0 ||
        radio.setSpreadingFactor(sf)!=0 || radio.clearIrqFlags(RADIOLIB_SX126X_IRQ_ALL)!=0 ||
        !radio_driver.hsmResume()) return false;
    held=false; owner->restored();
    return true;
  }
  void verifier(const char* pass,uint8_t* out) const {
    // Provisioning only. A grant requires an authenticated login in a later phase.
    mesh::Utils::sha256(out,32,identity,PUB_KEY_SIZE,
                        reinterpret_cast<const uint8_t*>(pass),strlen(pass));
  }
  bool read(int slot,Record& r) const {
    if (!fs) return false;
#ifdef ESP32
    File f=fs->open(path(slot),FILE_READ);
#else
    File f=fs->open(path(slot),FILE_O_READ);
#endif
    if (!f) return false;
    bool ok=f.size()==sizeof(r) && f.read(reinterpret_cast<uint8_t*>(&r),sizeof(r))==int(sizeof(r));
    f.close();
    return ok;
  }
  bool write(int slot,const Record& r) {
    if (!fs || (fs->exists(path(slot)) && !fs->remove(path(slot)))) return false;
#ifdef ESP32
    File f=fs->open(path(slot),FILE_WRITE);
#else
    File f=fs->open(path(slot),FILE_O_WRITE);
#endif
    if (!f) return false;
    bool ok=f.write(reinterpret_cast<const uint8_t*>(&r),sizeof(r))==sizeof(r);
    f.close();
    return ok;
  }
};
} // namespace survey
} // namespace hsm
