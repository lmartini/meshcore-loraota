// SPDX-License-Identifier: MIT
#pragma once
#include "BlockIO.h"
#include <Arduino.h>
#include <freertos/semphr.h>
#include <USBMSC.h>
#include <wear_levelling.h>
#include <ff.h>
#include <atomic>
namespace lora_sender {
class Storage:public BlockBackend {
public:
  Storage():io_(*this) {}
  bool begin();
  bool format();
#if defined(ESP32) && defined(Vision_Master_E290)
  void suspendForBatterySleep(); // terminal: caller must enter deep sleep
#endif
  bool exportUSB();
  bool pollEject();
  bool reclaimDisconnected();
  bool local() const { return mounted_&&!exported_; }
  bool exported() const { return exported_; }
  bool available() const { return available_; }
  bool ioError() const { return io_error_; }
  size_t size() const override { return bytes_; }
  size_t eraseSize() const override { return erase_size_; }
  bool read(size_t offset,void* data,size_t n) override;
  bool erase(size_t offset,size_t n) override;
  bool write(size_t offset,const void* data,size_t n) override;
  BlockIO& blocks() { return io_; }
  SemaphoreHandle_t mutex() { return mutex_; }
private:
  bool mountLocal();
  static int32_t usbRead(uint32_t lba,uint32_t offset,void* buffer,uint32_t size);
  static int32_t usbWrite(uint32_t lba,uint32_t offset,uint8_t* buffer,uint32_t size);
  static bool usbStartStop(uint8_t power,bool start,bool eject);
  USBMSC msc_;
  BlockIO io_;
  wl_handle_t wl_=WL_INVALID_HANDLE;
  FATFS* fs_=nullptr;
  SemaphoreHandle_t mutex_=nullptr;
  size_t bytes_=0,erase_size_=0;
  uint8_t drive_number_=0xff;
  char drive_[4]{};
  bool available_=false,mounted_=false;
  std::atomic<bool> exported_{false},ejected_{false},io_error_{false};
};
extern Storage storage;
}
