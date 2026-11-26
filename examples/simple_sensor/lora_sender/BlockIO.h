// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
namespace lora_sender {
class BlockBackend {
public:
  virtual ~BlockBackend()=default;
  virtual size_t size() const=0;
  virtual size_t eraseSize() const=0;
  virtual bool read(size_t offset,void* data,size_t length)=0;
  virtual bool erase(size_t offset,size_t length)=0;
  virtual bool write(size_t offset,const void* data,size_t length)=0;
};
// Both FatFs and USB see 512-byte logical sectors. The wear-levelled flash can
// have a larger erase unit. No write is acknowledged while data is only in RAM.
// Callers serialize access; this class intentionally has no filesystem ownership.
class BlockIO {
  BlockBackend& backend_;
  uint8_t scratch_[4096];
public:
  explicit BlockIO(BlockBackend& backend):backend_(backend) {}
  bool valid() const { size_t n=backend_.eraseSize(); return n>=512&&n<=4096&&!(n%512)&&backend_.size()>=n&&!(backend_.size()%n); }
  uint32_t sectors() const { return uint32_t(backend_.size()/512); }
  bool range(uint64_t offset,size_t n) const { return valid()&&offset<=backend_.size()&&n<=backend_.size()-offset; }
  bool read(uint64_t offset,void* data,size_t n) {
    return range(offset,n)&&(!n||backend_.read(size_t(offset),data,n));
  }
  bool write(uint64_t offset,const void* data,size_t n) {
    if(!range(offset,n)) return false;
    const uint8_t* p=static_cast<const uint8_t*>(data);
    size_t unit=backend_.eraseSize();
    while(n) {
      size_t base=size_t(offset)/unit*unit, within=size_t(offset)%unit;
      size_t take=unit-within; if(take>n) take=n;
      if(!backend_.read(base,scratch_,unit)) return false;
      memcpy(scratch_+within,p,take);
      if(!backend_.erase(base,unit)||!backend_.write(base,scratch_,unit)) return false;
      p+=take; offset+=take; n-=take;
    }
    return true;
  }
};
}
