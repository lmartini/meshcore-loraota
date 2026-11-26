#if defined(MESHCORE_LORA_OTA_SENDER) || defined(MESHCORE_LORA_OTA_COMPANION)
// SPDX-License-Identifier: MIT
#include "Storage.h"
#include <USB.h>
#include <esp_vfs_fat.h>
#include <diskio_impl.h>
#include <esp_partition.h>
#include <stdio.h>
#include <tusb.h>

namespace lora_sender {
Storage storage; // registers MSC before Arduino's automatic USB startup
class Lock {
  SemaphoreHandle_t mutex_;
public:
  explicit Lock(SemaphoreHandle_t m):mutex_(m) { xSemaphoreTake(mutex_,portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mutex_); }
};
static DSTATUS diskStatus(BYTE) { return storage.available()?0:STA_NOINIT; }
static DRESULT diskRead(BYTE,BYTE* data,DWORD sector,UINT count) {
  Lock lock(storage.mutex());
  if(sector>storage.blocks().sectors()||count>storage.blocks().sectors()-sector) return RES_PARERR;
  return !storage.exported()&&storage.blocks().read(uint64_t(sector)*512,data,size_t(count)*512)?RES_OK:RES_ERROR;
}
static DRESULT diskWrite(BYTE,const BYTE* data,DWORD sector,UINT count) {
  Lock lock(storage.mutex());
  if(sector>storage.blocks().sectors()||count>storage.blocks().sectors()-sector) return RES_PARERR;
  return !storage.exported()&&storage.blocks().write(uint64_t(sector)*512,data,size_t(count)*512)?RES_OK:RES_ERROR;
}
static DRESULT diskIoctl(BYTE,BYTE cmd,void* data) {
  if(storage.exported()||!storage.available()) return RES_NOTRDY;
  switch(cmd) {
    case CTRL_SYNC: return RES_OK; // all writes are synchronous
    case GET_SECTOR_COUNT: *static_cast<DWORD*>(data)=storage.blocks().sectors(); return RES_OK;
    case GET_SECTOR_SIZE: *static_cast<WORD*>(data)=512; return RES_OK;
    case GET_BLOCK_SIZE: *static_cast<DWORD*>(data)=storage.eraseSize()/512; return RES_OK;
    default: return RES_PARERR;
  }
}
bool Storage::read(size_t offset,void* data,size_t n) { return wl_read(wl_,offset,data,n)==ESP_OK; }
bool Storage::erase(size_t offset,size_t n) { return wl_erase_range(wl_,offset,n)==ESP_OK; }
bool Storage::write(size_t offset,const void* data,size_t n) { return wl_write(wl_,offset,data,n)==ESP_OK; }
bool Storage::begin() {
  mutex_=xSemaphoreCreateMutex(); if(!mutex_) return false;
  const esp_partition_t* part=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_FAT,"otastore");
  if(!part||uint64_t(part->address)+part->size>ESP.getFlashChipSize()) return false;
  if(wl_mount(part,&wl_)!=ESP_OK) return false;
  bytes_=wl_size(wl_); erase_size_=wl_sector_size(wl_);
  if(!io_.valid()||ff_diskio_get_drive(&drive_number_)!=ESP_OK||drive_number_>9) return false;
  snprintf(drive_,sizeof(drive_),"%u:",drive_number_);
  static const ff_diskio_impl_t impl={diskStatus,diskStatus,diskRead,diskWrite,diskIoctl};
  ff_diskio_register(drive_number_,&impl);
  if(esp_vfs_fat_register("/ota",drive_,8,&fs_)!=ESP_OK) return false;
  available_=true;
  msc_.vendorID("MeshCore"); msc_.productID("LoRa OTA files"); msc_.productRevision("1.0");
  msc_.onRead(usbRead); msc_.onWrite(usbWrite); msc_.onStartStop(usbStartStop);
  msc_.mediaPresent(false);
  if(!msc_.begin(io_.sectors(),512)) { available_=false; return false; }
  USB.begin();
  return mountLocal(); // never format an existing filesystem automatically
}
bool Storage::mountLocal() {
  if(!available_||exported_) return false;
  mounted_=f_mount(fs_,drive_,1)==FR_OK; return mounted_;
}
#if defined(ESP32) && defined(Vision_Master_E290)
void Storage::suspendForBatterySleep() {
  exported_ = false;
  msc_.mediaPresent(false);
  // Drain a synchronous write already in progress and prevent queued callbacks
  // from starting another. Keep the mutex until deep sleep resets all tasks.
  // A broken flash task must not block battery protection indefinitely.
  if (mutex_) xSemaphoreTake(mutex_, pdMS_TO_TICKS(1000));
}
#endif
bool Storage::format() {
  if(!available_||exported_) return false;
  f_mount(nullptr,drive_,0); mounted_=false;
  static uint8_t work[4096];
  if(f_mkfs(drive_,FM_FAT|FM_SFD,0,work,sizeof(work))!=FR_OK) return false;
  if(!mountLocal()) return false;
  // The prebuilt Arduino FatFs library omits f_setlabel. The host may label
  // this ordinary FAT volume after it is exported.
  FILE* f=fopen("/ota/README.TXT","w");
  if(f) {
#ifdef MESHCORE_LORA_OTA_COMPANION
    fputs("Copy paired application-only RAK .bin files here.\r\n"
          "Arm the target through this E290 companion to capture its session.\r\n"
          "Keys are held separately; SESSION.TXT is not used by this build.\r\n"
          "Safely eject before selecting a receiver and firmware file.\r\n",f);
#else
    fputs("Copy paired RAK firmware.bin files here.\r\n"
          "SESSION.TXT: session 912.000 <32 hex digits from target CLI>\r\n"
          "Safely eject this drive to return to the sender menu.\r\n"
          "Use BOOT to move, USER to select, hold USER to send.\r\n",f);
#endif
    fclose(f);
  }
  io_error_=false; return true;
}
bool Storage::exportUSB() {
  if(!available_||!mounted_||exported_) return false;
  // Caller has closed every FILE before handing the volume to the host.
  if(f_mount(nullptr,drive_,0)!=FR_OK) return false;
  mounted_=false; ejected_=false; io_error_=false;
  { Lock lock(mutex_); exported_=true; }
  msc_.mediaPresent(true); return true;
}
bool Storage::pollEject() {
  if(!ejected_.exchange(false)) return false;
  mountLocal(); return true;
}
bool Storage::reclaimDisconnected() {
  if(tud_mounted()) return false;
  Lock lock(mutex_);
  if(!exported_) return false;
  exported_=false; msc_.mediaPresent(false); ejected_=true; return true;
}
int32_t Storage::usbRead(uint32_t lba,uint32_t offset,void* buffer,uint32_t n) {
  Lock lock(storage.mutex_);
  if(!storage.exported_) return -1;
  bool ok=storage.io_.read(uint64_t(lba)*512+offset,buffer,n);
  if(!ok) storage.io_error_=true;
  return ok?int32_t(n):-1;
}
int32_t Storage::usbWrite(uint32_t lba,uint32_t offset,uint8_t* buffer,uint32_t n) {
  Lock lock(storage.mutex_);
  if(!storage.exported_) return -1;
  bool ok=storage.io_.write(uint64_t(lba)*512+offset,buffer,n);
  if(!ok) storage.io_error_=true;
  return ok?int32_t(n):-1;
}
bool Storage::usbStartStop(uint8_t,bool start,bool eject) {
  Lock lock(storage.mutex_);
  if(start) return storage.exported_; // host cannot reclaim a locally mounted disk
  if(eject&&storage.exported_) {
    storage.exported_=false; storage.msc_.mediaPresent(false); storage.ejected_=true;
  }
  return true;
}
}

// Arduino-ESP32 2.0.17 otherwise rejects SYNCHRONIZE CACHE. All writes in this
// driver already reach flash before their callback returns, so sync is a no-op.
extern "C" int32_t __real_tud_msc_scsi_cb(uint8_t,const uint8_t[16],void*,uint16_t);
extern "C" int32_t __wrap_tud_msc_scsi_cb(uint8_t lun,const uint8_t cmd[16],void* data,uint16_t n) {
  if(lun==0&&(cmd[0]==0x35||cmd[0]==0x91)) {
    return lora_sender::storage.exported()?0:-1;
  }
  return __real_tud_msc_scsi_cb(lun,cmd,data,n);
}

#endif // MESHCORE_LORA_OTA_SENDER
