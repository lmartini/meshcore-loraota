// SPDX-License-Identifier: MIT
#ifdef MESHCORE_WIO_L1_OTA
#include "Settings.h"
#include <InternalFileSystem.h>
#include <stddef.h>
#include <string.h>
namespace companion_ota {
static const char* paths[]={"/ota-key0","/ota-key1"};
uint32_t WioSettings::checksum(const Record& r){
  uint32_t crc=0xffffffff;const auto* p=reinterpret_cast<const uint8_t*>(&r);
  for(size_t i=0;i<offsetof(Record,checksum);++i){crc^=p[i];for(unsigned b=0;b<8;++b)crc=(crc>>1)^(0xedb88320u&uint32_t(-int32_t(crc&1)));}
  return ~crc;
}
bool WioSettings::read(unsigned slot,Record& r){
  Adafruit_LittleFS_Namespace::File f(InternalFS);
  if(!f.open(paths[slot],Adafruit_LittleFS_Namespace::FILE_O_READ))return false;
  bool ok=f.size()==sizeof(r)&&f.read(&r,sizeof(r))==int(sizeof(r));f.close();
  return ok&&r.magic==0x3141544f&&r.version==1&&r.length==sizeof(r)&&r.fsk<=1&&r.checksum==checksum(r);
}
bool WioSettings::begin(const char*,bool){
  Record a{},b{};bool av=read(0,a),bv=read(1,b);
  if(av||bv){slot_=bv&&(!av||int32_t(b.generation-a.generation)>0)?1:0;current_=slot_?b:a;valid_=true;}
  return true;
}
bool WioSettings::save(Record& next){
  next.magic=0x3141544f;next.version=1;next.length=sizeof(next);next.generation=current_.generation+1;
  next.checksum=checksum(next);unsigned slot=valid_?(slot_^1):0;
  InternalFS.remove(paths[slot]);Adafruit_LittleFS_Namespace::File f(InternalFS);
  if(!f.open(paths[slot],Adafruit_LittleFS_Namespace::FILE_O_WRITE))return false;
  bool ok=f.write(reinterpret_cast<const uint8_t*>(&next),sizeof(next))==sizeof(next);f.close();
  Record check{};if(!ok||!read(slot,check)||memcmp(&next,&check,sizeof(next)))return false;
  current_=next;slot_=slot;valid_=true;return true;
}
size_t WioSettings::getBytes(const char*,void* out,size_t n)const{
  if(!valid_||n!=sizeof(current_.entries))return 0;memcpy(out,current_.entries,n);return n;
}
size_t WioSettings::putBytes(const char*,const void* data,size_t n){
  if(n!=sizeof(current_.entries))return 0;Record next=current_;memcpy(next.entries,data,n);return save(next)?n:0;
}
size_t WioSettings::putBool(const char*,bool value){Record next=current_;next.fsk=value;return save(next)?1:0;}
}
#endif
