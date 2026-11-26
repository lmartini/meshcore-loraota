// SPDX-License-Identifier: MIT
#ifdef MESHCORE_NRF_CLI_OTA
#include "Settings.h"
#include <InternalFileSystem.h>
#include <stddef.h>
#include <string.h>
#include <memory>
#include <new>
namespace companion_ota {
static const char* paths[]={"/ota-key0","/ota-key1"};
uint32_t CliSettings::checksum(const Record& r){
  uint32_t crc=0xffffffff;const auto* p=reinterpret_cast<const uint8_t*>(&r);
  for(size_t i=0;i<offsetof(Record,checksum);++i){crc^=p[i];for(unsigned b=0;b<8;++b)crc=(crc>>1)^(0xedb88320u&uint32_t(-int32_t(crc&1)));}
  return ~crc;
}
bool CliSettings::read(unsigned slot,Record& r){
  Adafruit_LittleFS_Namespace::File f(InternalFS);
  if(!f.open(paths[slot],Adafruit_LittleFS_Namespace::FILE_O_READ))return false;
  bool ok=f.size()==sizeof(r)&&f.read(&r,sizeof(r))==int(sizeof(r));f.close();
  return ok&&r.magic==0x3141544f&&r.version==1&&r.length==sizeof(r)&&r.fsk<=1&&r.checksum==checksum(r);
}
bool CliSettings::begin(const char*,bool){
  // The nRF52 loop task has only 4 KB of stack. Keep whole settings records
  // off it, including during readback after a successful flash write.
  std::unique_ptr<Record[]> records(new(std::nothrow) Record[2]{});
  if(!records)return false;
  Record& a=records.get()[0];Record& b=records.get()[1];
  bool av=read(0,a),bv=read(1,b);
  if(av||bv){slot_=bv&&(!av||int32_t(b.generation-a.generation)>0)?1:0;current_=slot_?b:a;valid_=true;}
  return true;
}
bool CliSettings::save(Record& next){
  std::unique_ptr<Record> check(new(std::nothrow) Record{});
  if(!check)return false; // Fail before changing flash if memory is unavailable.
  next.magic=0x3141544f;next.version=1;next.length=sizeof(next);next.generation=current_.generation+1;
  next.checksum=checksum(next);unsigned slot=valid_?(slot_^1):0;
  InternalFS.remove(paths[slot]);Adafruit_LittleFS_Namespace::File f(InternalFS);
  if(!f.open(paths[slot],Adafruit_LittleFS_Namespace::FILE_O_WRITE))return false;
  bool ok=f.write(reinterpret_cast<const uint8_t*>(&next),sizeof(next))==sizeof(next);f.close();
  if(!ok||!read(slot,*check)||memcmp(&next,check.get(),sizeof(next)))return false;
  current_=next;slot_=slot;valid_=true;return true;
}
size_t CliSettings::getBytes(const char*,void* out,size_t n)const{
  if(!valid_||n!=sizeof(current_.entries))return 0;memcpy(out,current_.entries,n);return n;
}
size_t CliSettings::putBytes(const char*,const void* data,size_t n){
  if(n!=sizeof(current_.entries))return 0;
  std::unique_ptr<Record> next(new(std::nothrow) Record(current_));
  if(!next)return 0;
  memcpy(next->entries,data,n);return save(*next)?n:0;
}
size_t CliSettings::putBool(const char*,bool value){
  std::unique_ptr<Record> next(new(std::nothrow) Record(current_));
  if(!next)return 0;
  next->fsk=value;return save(*next)?1:0;
}
}
#endif
