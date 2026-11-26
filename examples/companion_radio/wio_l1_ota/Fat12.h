// SPDX-License-Identifier: MIT
#pragma once
#ifdef MESHCORE_WIO_L1_OTA
#include <stdint.h>
#include <string.h>
namespace wio_fat12 {
// 2 MiB FAT12 superfloppy: 4096 sectors - 1 reserved - 24 FAT - 8 root
// = 4063 data clusters (<4085). 512-byte clusters, two FATs, 128 root entries.
inline void sector(uint32_t lba,uint8_t out[512]){
  memset(out,0,512);
  if(lba==0){
    out[0]=0xeb;out[1]=0x3c;out[2]=0x90;memcpy(out+3,"MSDOS5.0",8);
    out[11]=0;out[12]=2;out[13]=1;out[14]=1;out[16]=2;out[17]=128;
    out[19]=0;out[20]=16;out[21]=0xf8;out[22]=12;
    out[24]=32;out[26]=64;out[36]=0x80;out[38]=0x29;
    out[39]=0x4c;out[40]=0x31;out[41]=0x4f;out[42]=0x54;
    memcpy(out+43,"WIO OTA    ",11);memcpy(out+54,"FAT12   ",8);out[510]=0x55;out[511]=0xaa;
  }else if(lba==1||lba==13){out[0]=0xf8;out[1]=0xff;out[2]=0xff;}
  else if(lba==25){memcpy(out,"WIO OTA    ",11);out[11]=0x08;}
}
}
#endif
