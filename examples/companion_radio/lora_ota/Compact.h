// SPDX-License-Identifier: MIT
#pragma once
#include <target.h>
#include <meshcore/Controller.h>
#include "../../simple_sensor/lora_sender/Buttons.h"
extern hsm::live::Controller hsmController;
#ifdef HSM_V4_OTA
#include <SPIFFS.h>
#include <Preferences.h>
namespace companion_ota {
struct Storage {
  bool begin() { return local(); }
  bool local() const { return SPIFFS.totalBytes()!=0; }
  bool exported() const { return false; }
};
class FileImage:public lora_sender::ImageReader {
  fs::File file;
public:
  bool open(const char* name) {
    close(); char path[64]; snprintf(path,sizeof(path),"/ota/%s",name);
    file=SPIFFS.open(path,"r");
    if (!file || file.size()<8 || file.size()>lora_sender::MAX_IMAGE_SIZE) { close(); return false; }
    return true;
  }
  void close() { file.close(); }
  uint32_t size() const override { return file.size(); }
  bool read(uint32_t offset,uint8_t* dst,size_t n) override {
    return file && offset<=size() && n<=size()-offset &&
      (file.position()==offset || file.seek(offset)) && file.read(dst,n)==n;
  }
};
}
#else
#include <InternalFileSystem.h>
#include <CustomLFS.h>
extern CustomLFS ExtraFS;
#endif
