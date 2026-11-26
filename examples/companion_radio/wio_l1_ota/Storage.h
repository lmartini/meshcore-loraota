// SPDX-License-Identifier: MIT
#pragma once
#ifdef MESHCORE_WIO_L1_OTA
#include "Port.h"
#include <Arduino.h>
#include <Adafruit_SPIFlash.h>
#include <Adafruit_TinyUSB.h>
#include <semphr.h>
#include <atomic>
namespace lora_sender {
class Storage {
  Adafruit_FlashTransport_QSPI bus_;
  Adafruit_SPIFlash flash_{&bus_};
  FatVolume fat_;Adafruit_USBD_MSC msc_;
  SemaphoreHandle_t mutex_=nullptr;
  bool usb_started_=false,available_=false,mounted_=false;
  std::atomic<bool> exported_{false},ejected_{false},io_error_{false};
  static int32_t usbRead(uint32_t lba,void* data,uint32_t n);
  static int32_t usbWrite(uint32_t lba,uint8_t* data,uint32_t n);
  static void usbFlush();
  static bool usbStartStop(uint8_t power,bool start,bool eject);
  bool mountLocal();
public:
  bool beginUSB();bool begin();bool format();bool exportUSB();bool pollEject();bool reclaimDisconnected();
  bool local()const{return mounted_&&!exported_;}
  bool exported()const{return exported_;}bool available()const{return available_;}bool ioError()const{return io_error_;}
  FatVolume* volume(){return &fat_;}
};
extern Storage storage;
}
#endif
