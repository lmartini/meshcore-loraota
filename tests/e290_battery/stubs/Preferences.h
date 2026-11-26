#pragma once
#include <map>
#include <string>
#include <vector>
#include <cstring>
namespace mock_nvs {
extern std::map<std::string,std::vector<uint8_t>> records;
extern bool fail_write, corrupt_write;
}
struct Preferences {
 bool begin(const char*,bool) { return true; }
 void end() {}
 size_t getBytesLength(const char* k) {return mock_nvs::records[k].size();}
 size_t getBytes(const char* k,void* dst,size_t n) {
  auto& bytes=mock_nvs::records[k]; if(bytes.size()!=n)return 0;
  memcpy(dst,bytes.data(),n);return n;
 }
 size_t putBytes(const char* k,const void* data,size_t n) {
  if(mock_nvs::fail_write)return 0;
  auto b=static_cast<const uint8_t*>(data);mock_nvs::records[k].assign(b,b+n);
  if(mock_nvs::corrupt_write)mock_nvs::records[k][n-1]^=1;
  return n;
 }
};
