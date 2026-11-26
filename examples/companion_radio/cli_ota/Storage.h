// SPDX-License-Identifier: MIT
#pragma once
#ifdef MESHCORE_NRF_CLI_OTA
#if !defined(NRF52_PLATFORM) || !defined(QSPIFLASH) || !defined(BLE_PIN_CODE)
#error "CLI OTA requires nRF52 BLE and the existing QSPI filesystem"
#endif
#include <Arduino.h>
#include <CustomLFS_QSPIFlash.h>
#include <InternalFileSystem.h>
#include "../../simple_sensor/lora_sender/Protocol.h"
namespace companion_ota {
using OTAFile=Adafruit_LittleFS_Namespace::File;
using namespace Adafruit_LittleFS_Namespace;
class Storage {
 bool ready_=false;
public:
 bool begin(){
   auto root=QSPIFlash.open("/",FILE_O_READ);ready_=bool(root)&&root.isDirectory();root.close();
   if(ready_&&!QSPIFlash.exists("/ota"))ready_=QSPIFlash.mkdir("/ota");
   if(ready_){auto d=QSPIFlash.open("/ota",FILE_O_READ);ready_=bool(d)&&d.isDirectory();d.close();}
   if(ready_)QSPIFlash.remove("/ota/.upload");return ready_;
 }
 bool local()const{return ready_;}bool exported()const{return false;}
 bool writeSessions(const char* data,size_t n){
   if(!ready_)return false;QSPIFlash.remove("/ota/ota-sessions.txt");
   auto f=QSPIFlash.open("/ota/ota-sessions.txt",FILE_O_WRITE);
   if(!f)return false;bool ok=f.write(reinterpret_cast<const uint8_t*>(data),n)==n;f.close();return ok;
 }
 bool readSessions(char* data,size_t cap,size_t& n){
   n=0;if(!ready_)return false;auto f=QSPIFlash.open("/ota/ota-sessions.txt",FILE_O_READ);
   if(!f)return false;if(f.size()>=cap){f.close();return false;}n=f.size();bool ok=f.read(data,n)==int(n);f.close();return ok;
 }
};
class FileImage:public lora_sender::ImageReader {
 OTAFile file{QSPIFlash};uint32_t bytes=0;
public:
 bool openPath(const char* path){close();if(!file.open(path,FILE_O_READ))return false;bytes=file.size();if(bytes<8||bytes>lora_sender::MAX_IMAGE_SIZE){close();return false;}return true;}
 bool open(const char* name){char path[80];snprintf(path,sizeof(path),"/ota/%s",name);return openPath(path);}
 void close(){file.close();bytes=0;}
 uint32_t size()const override{return bytes;}
 bool read(uint32_t offset,uint8_t* data,size_t n)override{
   if(!file||offset>bytes||n>bytes-offset||!file.seek(offset))return false;
   bool ok=file.read(data,n)==int(n);yield();return ok;
 }
};
}
#endif
