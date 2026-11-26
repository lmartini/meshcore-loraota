// SPDX-License-Identifier: MIT
#ifdef MESHCORE_WIO_L1_OTA
#include "Storage.h"
#include "Fat12.h"
#include <flash_devices.h>

namespace lora_sender {
Storage storage;
class Lock {
  SemaphoreHandle_t mutex_;
public:
  explicit Lock(SemaphoreHandle_t m):mutex_(m){xSemaphoreTake(mutex_,portMAX_DELAY);}
  ~Lock(){xSemaphoreGive(mutex_);}
};
bool Storage::beginUSB(){
  if(usb_started_)return true;
  if(!mutex_)mutex_=xSemaphoreCreateMutex();if(!mutex_)return false;
  msc_.setID("MeshCore","Wio OTA files","1.0");msc_.setCapacity(4096,512);
  msc_.setReadWriteCallback(usbRead,usbWrite,usbFlush);msc_.setStartStopCallback(usbStartStop);
  msc_.setUnitReady(false);usb_started_=msc_.begin();return usb_started_;
}
bool Storage::begin() {
  if (!beginUSB()) {
#ifdef WIO_OTA_STORAGE_DEBUG
    Serial.println("OTA storage: USB MSC initialization failed");
#endif
    return false;
  }

  Lock lock(mutex_);

  static const SPIFlash_Device_t wio_flash_devices[] = {
    P25Q16H
  };

  if (!flash_.begin(wio_flash_devices, 1)) {
#ifdef WIO_OTA_STORAGE_DEBUG
    Serial.println("OTA storage: QSPI flash detection failed");
#endif
    return false;
  }

#ifdef WIO_OTA_STORAGE_DEBUG
  Serial.print("OTA storage: detected flash bytes=");
  Serial.println((unsigned long)flash_.size());
#endif

  if (flash_.size() != 2097152) {
#ifdef WIO_OTA_STORAGE_DEBUG
    Serial.println("OTA storage: expected 2097152 bytes");
#endif
    return false;
  }

  available_ = true;
  bool ok = mountLocal(); // Never automatically format existing data.

#ifdef WIO_OTA_STORAGE_DEBUG
  Serial.println(ok ? "OTA storage: FAT mounted"
                    : "OTA storage: FAT missing or invalid");
#endif
  return ok;
}

bool Storage::mountLocal(){
  if(!available_||exported_)return false;mounted_=fat_.begin(&flash_);return mounted_;
}
bool Storage::format(){
  if(!available_||exported_)return false;Lock lock(mutex_);fat_.end();mounted_=false;io_error_=false;
  // Clear all old QSPI data through the cached block driver, not just the FAT.
  uint8_t block[512];
  for(uint32_t lba=0;lba<4096;++lba){
    wio_fat12::sector(lba,block);
    if(!flash_.writeSector(lba,block)){io_error_=true;return false;}
    if((lba&31)==0)yield();
  }
  if(!flash_.syncDevice()){io_error_=true;return false;}return mountLocal();
}
bool Storage::exportUSB(){
 #ifdef WIO_OTA_STORAGE_DEBUG
  Serial.print("OTA storage: usb_started=");
  Serial.print(usb_started_);
  Serial.print(" available=");
  Serial.print(available_);
  Serial.print(" mounted=");
  Serial.print(mounted_);
  Serial.print(" exported=");
  Serial.println(exported_.load());

  if (!available_) {
    Serial.println("OTA storage: retrying initialization");
    begin();
  }
#endif

  // Existing code continues here, including the availability check
  // and Lock lock(mutex_).
  if(!available_||!mounted_||exported_)return false;Lock lock(mutex_);
  // App closes all file handles first. Host and firmware never share a mount.
  // Local SdFat access is read-only; formatting writes through flash_ directly.
  if(!fat_.cacheClear()||!flash_.syncDevice()){io_error_=true;return false;}
  fat_.end();mounted_=false;ejected_=false;io_error_=false;exported_=true;msc_.setUnitReady(true);return true;
}
bool Storage::pollEject(){
  if(!ejected_.exchange(false))return false;Lock lock(mutex_);mountLocal();return true;
}
bool Storage::reclaimDisconnected(){
  if(tud_mounted()||!exported_)return false;Lock lock(mutex_);
  if(!flash_.syncDevice()){io_error_=true;return false;}
  exported_=false;msc_.setUnitReady(false);ejected_=true;return true;
}
static bool validBlocks(uint32_t lba,uint32_t n){return n&&n%512==0&&lba<4096&&n/512<=4096-lba;}
int32_t Storage::usbRead(uint32_t lba,void* data,uint32_t n){
  Lock lock(storage.mutex_);if(!storage.exported_||!validBlocks(lba,n))return -1;
  bool ok=storage.flash_.readSectors(lba,static_cast<uint8_t*>(data),n/512);
  if(!ok)storage.io_error_=true;return ok?int32_t(n):-1;
}
int32_t Storage::usbWrite(uint32_t lba,uint8_t* data,uint32_t n){
  Lock lock(storage.mutex_);if(!storage.exported_||!validBlocks(lba,n))return -1;
  bool ok=storage.flash_.writeSectors(lba,data,n/512)&&storage.flash_.syncDevice();
  if(!ok)storage.io_error_=true;return ok?int32_t(n):-1;
}
void Storage::usbFlush(){Lock lock(storage.mutex_);if(storage.exported_&&!storage.flash_.syncDevice())storage.io_error_=true;}
bool Storage::usbStartStop(uint8_t,bool start,bool eject){
  Lock lock(storage.mutex_);if(start)return storage.exported_;
  if(eject&&storage.exported_){
    if(!storage.flash_.syncDevice()){storage.io_error_=true;return false;}
    storage.exported_=false;storage.msc_.setUnitReady(false);storage.ejected_=true;
  }return true;
}
}
#endif
