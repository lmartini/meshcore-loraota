// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <helpers/ui/DisplayDriver.h>

namespace companion_ota {
// All fields are copied on the radio task. No pointers into sessions, file
// readers, routing state or the sender escape to the display task.
struct TransferView {
  uint32_t serial, done, total, seconds, retries, frequency, period, renewals;
  unsigned level, mode, hops;
  int signal, noise, snr;
  bool recovering, probing;
  char target[33], file[96], phase[22];

  unsigned percent() const {
    return total ? unsigned(uint64_t(done > total ? total : done)*100/total) : 0;
  }

  void draw(DisplayDriver& panel, const char* cancel) const {
    panel.turnOn();
    panel.startFrame();
    panel.setTextSize(1);
    panel.setColor(UIColor::primary_txt);
    const bool tiny = panel.height() < 64;
    const bool wide = panel.width() >= 240;
    const int step = wide ? 16 : panel.isEink() ? 14 : tiny ? 10 : 9;
    const int margin = panel.isEink() ? 2 : 0;
    char buf[96];
    auto line = [&](int row, const char* s) {
      if (row*step+8 > panel.height()) return;
      char visible[96];
      snprintf(visible,sizeof(visible),"%s",s);
      for (char* p=visible; *p; ++p) if (*p<32 || *p>126) *p='?';
      size_t n=strlen(visible);
      while (n && panel.getTextWidth(visible)>panel.width()-2*margin) visible[--n]=0;
      panel.drawTextLeftAlign(margin,row*step,visible);
    };
    const unsigned minutes=seconds/60, sec=seconds%60;
    char rate[24];
    if (level==4) strcpy(rate,"GFSK 300k");
    else snprintf(rate,sizeof(rate),"SF%u BW%u",level==0?7:level==1?6:5,level==3?500:250);
    if (tiny) {
      snprintf(buf,sizeof(buf),"OTA %u%% r%u",percent(),unsigned(retries));
      line(0,buf);
      line(1,rate);
      snprintf(buf,sizeof(buf),"%u/%u KiB",unsigned(done/1024),unsigned(total/1024)); line(2,buf);
      if (signal!=999 && noise!=999) snprintf(buf,sizeof(buf),"R%d N%d",signal,noise);
      else snprintf(buf,sizeof(buf),"%u:%02u",minutes,sec);
      line(3,buf);
      return;
    }
    if (mode) {
      snprintf(buf,sizeof(buf),"HSM-%u %u hop%s %u%%",mode,hops,hops==1?"":"s",percent()); line(0,buf);
      line(1,*target ? target : "HSM link");
      snprintf(buf,sizeof(buf),"%u/%u B",unsigned(done),unsigned(total)); line(2,buf);
      if (*phase) {
        snprintf(buf,sizeof(buf),"Elapsed %u:%02u",minutes,sec); line(3,buf);
        line(4,phase);
      } else {
        snprintf(buf,sizeof(buf),"%u:%02u  retry %u",minutes,sec,unsigned(retries)); line(3,buf);
        snprintf(buf,sizeof(buf),"L%u P%u ext %u",level,unsigned(period),unsigned(renewals)); line(4,buf);
        if (signal) {
          snprintf(buf,sizeof(buf),"RX %d SNR %+d dB",signal,snr); line(5,buf);
        }
      }
      line(6,cancel);
      return;
    }
    char rx[12]="--", floor[12]="--";
    if (signal!=999) snprintf(rx,sizeof(rx),"%d",signal);
    if (noise!=999) snprintf(floor,sizeof(floor),"%d",noise);
    snprintf(buf,sizeof(buf),"OTA %u.%06u MHz",unsigned(frequency/1000000),unsigned(frequency%1000000));
    line(0,buf);
    snprintf(buf,sizeof(buf),"RX:%s N~:%s dBm",rx,floor); line(1,buf);
    line(2,target);
    snprintf(buf,sizeof(buf),"%u%% %u/%u",percent(),unsigned(done),unsigned(total)); line(3,buf);
    snprintf(buf,sizeof(buf),"%u:%02u  retry %u",minutes,sec,unsigned(retries)); line(4,buf);
    snprintf(buf,sizeof(buf),"%s%s",rate,recovering?" recovery":probing?" probe":""); line(5,buf);
    if (panel.isEink()) line(6,file);
    line(panel.isEink()?7:6,cancel);
  }
};

struct ViewTimer {
  uint32_t last=0;
  bool active=false;
  bool due(uint32_t now, bool eink) {
    if (active && uint32_t(now-last)<(eink ? 2000u : 500u)) return false;
    active=true;
    last=now;
    return true;
  }
};
}
