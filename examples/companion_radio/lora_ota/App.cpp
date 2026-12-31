#ifdef MESHCORE_LORA_OTA_COMPANION
// SPDX-License-Identifier: MIT
#include "App.h"
#include "../ConnectionMode.h"
#include "Sessions.h"
#include "SessionCache.h"
#include "TransferClock.h"
#include <esp_timer.h>
#include <math.h>
#include <helpers/CompanionNodePrefs.h>
#include "../../simple_sensor/lora_sender/Storage.h"
#include "../../simple_sensor/lora_sender/Buttons.h"
#include <target.h>
#include <Preferences.h>
#include <esp_system.h>
#include <dirent.h>
#include <sys/stat.h>
#include <strings.h>
#include <stdio.h>
#include "SessionToken.h"

extern RADIO_CLASS radio;
#ifdef HSM_OTA_CONTROLLER
#include <meshcore/Controller.h>
extern hsm::live::Controller hsmController;
extern bool startHsmMenu();
#endif
namespace companion_ota {
using namespace lora_sender;
static NodePrefs* prefs=nullptr;
static void (*restore_ui)()=nullptr;
static Preferences nv;
static bool fsk_enabled=false;
static bool nv_ready=false,enabled=false,enter_pending=false,leave_pending=false,dirty=true;
static uint32_t requested_at=0,frequency=912000000,last_paint=0;
static TransferClock transfer_clock;
static uint64_t transferNowMs(){return uint64_t(esp_timer_get_time())/1000u;}
static Entry entries[MAX_SESSIONS]{};
static Pending pending[MAX_SESSIONS]{};
static unsigned entry_count=0,chosen=0,next_pending=0;
static Button next_button,select_button;
static Sender sender;
static ImageInfo info{};
static Session session{};
static bool have_session=false;
struct Seen { uint8_t id[8]; uint32_t board,last; int entry; float rssi; };
static Seen seen[16]{};
static unsigned seen_count=0;
static char notice[96]="",files[32][96];
static unsigned file_count=0,selected=0,home=0,digit=0;
static char edit_frequency[11];
enum class Screen { Home, Targets, Saved, Files, Confirm, Sending, Result, USB, Frequency, Format };
static Screen screen=Screen::Home;
static const char* items[]={"Find receivers","Saved sessions","USB file transfer","Frequency","FSK boost","Format storage","Return to companion"
#ifdef HSM_OTA_CONTROLLER
  ,"HSM LoRaOTA"
#endif
};
static constexpr unsigned menuSize=sizeof(items)/sizeof(items[0]);
class FileImage: public ImageReader {
  FILE* file=nullptr; uint32_t bytes=0;
public:
  bool open(const char* name) {
    close(); char path[128]; snprintf(path,sizeof(path),"/ota/%s",name);
    file=fopen(path,"rb"); if(!file)return false;
    if(fseek(file,0,SEEK_END)){close();return false;}
    long n=ftell(file); if(n<8||n>long(MAX_IMAGE_SIZE)){close();return false;}
    bytes=uint32_t(n); return true;
  }
  void close(){if(file)fclose(file);file=nullptr;bytes=0;}
  uint32_t size() const override{return bytes;}
  bool read(uint32_t o,uint8_t* b,size_t n) override {
    return file&&o<=bytes&&n<=bytes-o&&!fseek(file,o,SEEK_SET)&&fread(b,1,n,file)==n;
  }
} image;
class SharedRadio: public Transport {
  float last_rssi = 0, noise_samples[16]{};
  bool ready=false, have_rssi=false, fsk_mode=false;
  uint32_t tuned_hz=912000000;
  unsigned noise_count=0, noise_next=0;
  uint32_t rx_started=0, noise_at=0;
public:
  bool configureFSK() override {
#ifdef HELTEC_E290_2W
    radio.setRfSwitchPins(SX126X_RXEN, RADIOLIB_NC); // TXEN is wired to DIO2.
#endif
    ready=false;fsk_mode=true;have_rssi=false;noise_count=noise_next=0;radio.clearDio1Action();
    uint8_t sync[]={0x4d,0x43,0x4f,0x54};
    if(radio.beginFSK(tuned_hz/1000000.0f,300.0f,75.0f,467.0f,22,256,1.8f,false)!=0||
       radio.setDio2AsRfSwitch(true)!=0||radio.setCurrentLimit(140)!=0||
       radio.setDataShaping(RADIOLIB_SHAPING_0_5)!=0||radio.setSyncWord(sync,4)!=0||
       radio.variablePacketLengthMode(255)!=0||radio.setCRC(2,0xffff,0x1021,false)!=0||
       radio.setWhitening(true,0x01ff)!=0||radio.setRxBoostedGainMode(true)!=0||
       radio.SX1262::startReceive()!=0)return false;
    fsk_mode=true;ready=true;rx_started=noise_at=millis();return true;
  }
  bool adaptive() const override { return true; }
  bool configure(uint8_t sf,uint8_t bw,uint8_t cr) override {
    // Sender policy emits only the four supported E290 speed levels.
    if(sf<5||sf>7||(bw!=5&&bw!=6)||cr!=1)return false;
    if(fsk_mode&&!begin(tuned_hz))return false;
    ready=false;
    if(radio.standby()!=0||radio.setSpreadingFactor(sf)!=0||
       radio.setBandwidth(bw==5?250.0f:500.0f)!=0||radio.setCodingRate(cr+4)!=0||
       radio.forceLDRO(false)!=0||radio.SX1262::startReceive()!=0)return false;
    noise_count=noise_next=0;have_rssi=false;rx_started=noise_at=millis();ready=true;return true;
  }
  float lastRSSI() const { return last_rssi; }
  bool hasRSSI() const { return have_rssi; }
  bool hasNoise() const { return noise_count!=0; }
  float noiseFloor() const {
    float value=noise_samples[0];
    for(unsigned i=1;i<noise_count;++i)if(noise_samples[i]<value)value=noise_samples[i];
    return value;
  }
  void sampleNoise() {
    const uint32_t now=millis();
    // Instantaneous RX RSSI, never packet RSSI. Sample only at idle boundaries.
    // The rolling minimum reduces contamination by short incoming packets;
    // sustained interference remains part of the measured channel floor.
    if(!ready||uint32_t(now-rx_started)<2||uint32_t(now-noise_at)<25||digitalRead(P_LORA_DIO_1))return;
    noise_at=now;
    const float value=radio.getRSSI(false);
    if(!isfinite(value)||value>=0||value< -200)return;
    noise_samples[noise_next]=value;noise_next=(noise_next+1)%16;
    if(noise_count<16)++noise_count;
  }
  bool begin(uint32_t hz) {
#ifdef HELTEC_E290_2W
    radio.setRfSwitchPins(SX126X_RXEN, RADIOLIB_NC);
#endif
    tuned_hz=hz;fsk_mode=false;
    ready=have_rssi=false;noise_count=noise_next=0;
    radio.clearDio1Action();
    if(radio.begin(hz/1000000.0f,250,7,5,0x12,22,12,1.8f,false)!=RADIOLIB_ERR_NONE)return false;
    ready=radio.setDio2AsRfSwitch(true)==0&&radio.setCurrentLimit(140)==0&&radio.setCRC(2)==0&&
      radio.explicitHeader()==0&&radio.invertIQ(false)==0&&radio.forceLDRO(false)==0&&
      radio.setRxBoostedGainMode(true)==0&&radio.SX1262::startReceive()==0;
    rx_started=noise_at=millis();return ready;
  }
  bool send(const uint8_t* p,size_t n) override {
    if(radio.standby()!=0||radio.startTransmit(p,n)!=0)return false;
    uint32_t start=millis();
    while(!digitalRead(P_LORA_DIO_1)) {
      if(uint32_t(millis()-start)>1000){radio.finishTransmit();return false;}
      delayMicroseconds(20);
    }
    ready=radio.finishTransmit()==0&&radio.SX1262::startReceive()==0;
    rx_started=millis();return ready;
  }
  int receive(uint8_t* p,size_t capacity) override {
    if(!digitalRead(P_LORA_DIO_1))return 0;
    size_t n=radio.getPacketLength(); int result=-1;
    if(n&&n<=capacity)result=radio.readData(p,n);else radio.standby();
    if(result==0){last_rssi=radio.getRSSI();have_rssi=true;} // capture packet status before restarting RX
    if(radio.SX1262::startReceive()!=0){ready=false;return -1;}
    rx_started=millis();
    return result==0?int(n):0;
  }
  uint32_t now() const override{return millis();}
} transport;
static void message(const char* s){snprintf(notice,sizeof(notice),"%s",s);dirty=true;}
static bool persist() {
  if(!nv_ready)return false;
  return nv.putBytes("sessions",entries,sizeof(entries))==sizeof(entries);
}
#include "SessionSharing.inc"
static void scanFiles() {
  file_count=selected=0;
  if(!storage.local())return;
  DIR* d=opendir("/ota"); if(!d)return;
  for(dirent* e=readdir(d);e;e=readdir(d)) {
    size_t n=strlen(e->d_name);
    if(n<5||n>=sizeof(files[0])||e->d_name[0]=='.'||strcasecmp(e->d_name+n-4,".bin"))continue;
    char path[128];struct stat st{};snprintf(path,sizeof(path),"/ota/%s",e->d_name);
    if(!stat(path,&st)&&S_ISREG(st.st_mode)&&file_count<32)strcpy(files[file_count++],e->d_name);
  }
  closedir(d);
  qsort(files,file_count,sizeof(files[0]),[](const void* a,const void* b){return strcasecmp((const char*)a,(const char*)b);});
}
static constexpr unsigned LIST_ROWS = 6;
static void line(int y,const char* s){display.drawTextEllipsized(2,y,display.width()-4,s);}
// Match the physical E290 buttons: USER on the left, BOOT on the right.
static void buttonLabels(int y, const char* user, const char* boot) {
  display.drawTextLeftAlign(2, y, user);
  display.drawTextRightAlign(display.width()-2, y, boot);
}
#ifdef HSM_OTA_CONTROLLER
// A separate picker in companion mode. The legacy sender owns its own radio,
// session and menu. HSM keeps MeshCore available for route negotiation.
void hsmPanel(hsm::live::TransferCLI& local) {
  static bool open=false,confirm=false,repaint=false,shown=false;
  static uint32_t last=0;
  auto& job=hsmController;
  if (job.discovering()) {
    if (next_button.update(digitalRead(0)==LOW,millis())==Button::Long) job.cancel();
    return;
  }
  if (!open) {
    open=repaint=true; confirm=shown=false; scanFiles();
    if (!file_count && job.picking()) job.reject("No local BIN files");
  }
  auto next=next_button.update(digitalRead(0)==LOW,millis());
  auto select=select_button.update(digitalRead(21)==LOW,millis());
  if (local.busy() && job.result()) return;
  if (job.result()) {
    if (shown && (next==Button::Short || select==Button::Short)) {
      job.dismiss(); image.close(); open=false;
      if (restore_ui) restore_ui();
      return;
    }
    if (shown) return;
    shown=repaint=true;
  } else if (job.picking()) {
    if (next==Button::Long) { job.cancel(); return; }
    if (next==Button::Short) {
      if (confirm) { image.close(); confirm=false; }
      else selected=(selected+1)%file_count;
      repaint=true;
    }
    if (!confirm && select==Button::Short) {
      const char* why=nullptr;
      if (!image.open(files[selected]) || !inspectImage(image,info,why)) {
        job.reject(why ? why : "Cannot open application"); return;
      }
      confirm=repaint=true;
    } else if (confirm && select==Button::Long) {
      job.select(image,info); repaint=true;
    }
  } else if (next==Button::Long) { job.cancel(); return; }
  if (local.busy() || job.transferring() || (!repaint && (job.picking() || millis()-last<15000))) return;
  repaint=false;
  display.turnOn(); display.startFrame(); display.setTextSize(1); display.setColor(UIColor::primary_txt);
  char text[140];
  snprintf(text,sizeof(text),"OTA %s %.32s",job.targetType(),job.targetName());
  line(0,text);
  if (job.picking() && !confirm) {
    for(unsigned i=(selected/6)*6;i<file_count && i<(selected/6)*6+6;i++) {
      snprintf(text,sizeof(text),"%c %s",i==selected?'>':' ',files[i]);line(20+14*(i%6),text);
    }
    buttonLabels(114,"USER: select","BOOT: next/hold exit");
  } else {
    snprintf(text,sizeof(text),"%s HSM-%u  %u hops  ID %02X%02X%02X%02X",
             job.automatic()?"Auto":"Manual",job.activeMode(),job.hops(),
             job.destination()[0],job.destination()[1],job.destination()[2],job.destination()[3]);
    line(18,text);
    if(file_count)line(36,files[selected]);
    if (job.picking()) {
      snprintf(text,sizeof(text),"Image board %u   %u bytes",unsigned(info.board),unsigned(info.size));line(54,text);
      line(74,job.continuousMode() ? "Continuous LoRaOTA" : "Segmented LoRaOTA");
      line(91,"Install this image on the target?");
      buttonLabels(114,"USER hold: update","BOOT: back");
    } else {
      job.status(text,local); line(58,text);
      buttonLabels(114,job.result() ? "USER: return" : "","BOOT hold: stop");
    }
  }
  display.endFrame(); last=millis();
}
#endif
static void paint() {
  // Throttle from refresh completion: e-paper work blocks the sender loop.
  display.turnOn();display.startFrame();display.setTextSize(1);display.setColor(UIColor::primary_txt);
  char text[128],noise[12]="--",signal[12]="--";
  if(transport.hasNoise())snprintf(noise,sizeof(noise),"%ld",lroundf(transport.noiseFloor()));
  if(transport.hasRSSI())snprintf(signal,sizeof(signal),"%ld",lroundf(transport.lastRSSI()));
  if(screen==Screen::Sending||screen==Screen::Result)
    snprintf(text,sizeof(text),"OTA %.6f RX:%s N~:%s dBm",frequency/1000000.0,signal,noise);
  else snprintf(text,sizeof(text),"OTA %.6f MHz N~:%s dBm",frequency/1000000.0,noise);
  line(0,text);
  switch(screen) {
    case Screen::Home:
      for(unsigned i=0;i<menuSize;++i){snprintf(text,sizeof(text),"%c %s%s",home==i?'>':' ',items[i],i==4?(fsk_enabled?": ON":": OFF"):"");line(16+(menuSize==8?10:11)*i,text);}
      line(99,notice);buttonLabels(114,"USER: select","BOOT: next");break;
    case Screen::Targets: case Screen::Saved: {
      unsigned count=screen==Screen::Targets?seen_count:entry_count;
      if(!count)line(30,screen==Screen::Targets?"Listening for armed receivers...":"Arm a receiver through this companion.");
      for(unsigned i=(selected/LIST_ROWS)*LIST_ROWS;i<count&&i<(selected/LIST_ROWS)*LIST_ROWS+LIST_ROWS;++i) {
        if(screen==Screen::Saved)snprintf(text,sizeof(text),"%c %u %s",selected==i?'>':' ',i+1,entries[i].name);
        else {auto& s=seen[i];char board_name[16];
          if(s.board==XIAO_BOARD)snprintf(board_name,sizeof(board_name),"XIAO");
          else if(s.board==PROMICRO_E22_BOARD)snprintf(board_name,sizeof(board_name),"ProMicro E22");
          else if(s.board==XIAO_S3_BOARD)snprintf(board_name,sizeof(board_name),"XIAO S3");
          else if(s.board==E290_BOARD)snprintf(board_name,sizeof(board_name),"E290");
          else if(s.board==E290_2W_BOARD)snprintf(board_name,sizeof(board_name),"E290 2W");
          else snprintf(board_name,sizeof(board_name),"RAK%u",unsigned(s.board));
          snprintf(text,sizeof(text),"%c %s %02x%02x%02x%02x %s",selected==i?'>' :' ',board_name,s.id[0],s.id[1],s.id[2],s.id[3],s.entry<0?"NO KEY":entries[s.entry].name);}
        const int y=22+13*(i%LIST_ROWS);
        if(screen==Screen::Targets) {
          char signal[20];snprintf(signal,sizeof(signal),"%ld dBm",lroundf(seen[i].rssi));
          const int signal_width=display.getTextWidth(signal);
          display.drawTextEllipsized(2,y,display.width()-signal_width-12,text);
          display.drawTextRightAlign(display.width()-2,y,signal);
        } else line(y,text);
      }
      line(99,notice);buttonLabels(114,"USER: select","BOOT: next/hold back");break;
    }
    case Screen::Files:
      if(!file_count)line(30,"No .bin files. Copy via USB first.");
      for(unsigned i=(selected/LIST_ROWS)*LIST_ROWS;i<file_count&&i<(selected/LIST_ROWS)*LIST_ROWS+LIST_ROWS;++i){snprintf(text,sizeof(text),"%c %s",selected==i?'>':' ',files[i]);line(22+13*(i%LIST_ROWS),text);}
      line(99,notice);buttonLabels(114,"USER: select","BOOT: next/hold back");break;
    case Screen::Confirm:
      line(20,entries[chosen].name);line(38,files[selected]);
      if(info.board==XIAO_BOARD)snprintf(text,sizeof(text),"XIAO  %u bytes",unsigned(info.size));
      else if(info.board==PROMICRO_E22_BOARD)snprintf(text,sizeof(text),"ProMicro E22  %u bytes",unsigned(info.size));
      else if(info.board==XIAO_S3_BOARD)snprintf(text,sizeof(text),"XIAO S3  %u bytes",unsigned(info.size));
      else if(info.board==E290_BOARD)snprintf(text,sizeof(text),"E290  %u bytes",unsigned(info.size));
      else if(info.board==E290_2W_BOARD)snprintf(text,sizeof(text),"E290 2W  %u bytes",unsigned(info.size));
      else snprintf(text,sizeof(text),"RAK%u  %u bytes",unsigned(info.board),unsigned(info.size));
      line(56,text);
      line(77,"Overwrites target; no rollback");line(96,notice);buttonLabels(114,"USER hold 2s: send","BOOT: back");break;
    case Screen::Sending:
      line(20,entries[chosen].name);line(38,files[selected]);
      snprintf(text,sizeof(text),"%u%%  %u/%u bytes",unsigned(sender.offset()*100/sender.size()),unsigned(sender.offset()),unsigned(sender.size()));line(58,text);
      {
        const uint64_t seconds=transfer_clock.elapsed(transferNowMs())/1000u;
        snprintf(text,sizeof(text),"Retries %u  Elapsed %u:%02u",unsigned(sender.retries()),
                 unsigned(seconds/60u),unsigned(seconds%60u));line(80,text);
      }
      if(sender.speedLevel()==4)snprintf(text,sizeof(text),"GFSK 300k BW467%s",sender.recovering()?" recovering":sender.probingFSK()?" probing":" auto");
      else snprintf(text,sizeof(text),"SF%u BW%u CR4/5%s",sender.speedLevel()==0?7:sender.speedLevel()==1?6:5,
               sender.speedLevel()==3?500:250,sender.recovering()?" recovering":" auto");line(97,text);
      buttonLabels(114,"USER hold 2s: cancel","");break;
    case Screen::Result: {
      const bool complete=sender.state()==Sender::State::Complete;
      const uint32_t total=sender.size();
      const uint32_t sent=sender.offset()<total?sender.offset():total;
      const unsigned percent10=total?unsigned(uint64_t(sent)*1000u/total):0;
      line(20,complete?"Transfer complete":"Transfer aborted");
      snprintf(text,sizeof(text),"Transferred: %u / %u bytes",unsigned(sent),unsigned(total));line(36,text);
      snprintf(text,sizeof(text),"Remaining: %u bytes (%u.%u%% sent)",unsigned(total-sent),percent10/10,percent10%10);line(50,text);
      const uint64_t seconds=transfer_clock.elapsed(transferNowMs())/1000u;
      snprintf(text,sizeof(text),"Elapsed %u:%02u  Retries %u",unsigned(seconds/60u),
               unsigned(seconds%60u),unsigned(sender.retries()));line(66,text);
      line(82,complete?"Image accepted; target reboot pending.":sender.error());
      line(98,complete?"Saved session retained.":sender.dataSent()?"Retry available; session retained.":"No application data sent.");
      buttonLabels(114,"USER: menu","BOOT: menu");break;
    }
    case Screen::USB:
      line(28,"Copy .bin files to the USB drive.");line(53,"Safely eject on the computer.");line(80,storage.ioError()?"Storage I/O error: check copied files":"Companion keys are stored separately.");buttonLabels(114,"USER hold: return after unplug","");break;
    case Screen::Frequency:
      line(25,edit_frequency);snprintf(text,sizeof(text),"Editing digit %u of 9",digit+1);line(47,text);
      buttonLabels(72,"USER: next digit","BOOT: increment");line(94,notice);buttonLabels(114,"USER hold: save","BOOT hold: cancel");break;
    case Screen::Format:
      line(24,"FORMAT FIRMWARE STORAGE?");line(49,"Deletes all uploaded firmware files.");line(73,"Companion settings and keys retained.");buttonLabels(114,"USER hold 2s: format","BOOT: cancel");break;
  }
  display.endFrame();last_paint=millis();dirty=false;
}
static bool restoreRadio() {
  radio.standby();
  if(!radio.std_init())return false;
  radio_driver.begin();
  radio_driver.setParams(prefs->freq,prefs->bw,prefs->sf,prefs->cr);
  radio_driver.setTxPower(prefs->tx_power_dbm);
  radio_driver.setRxBoostedGainMode(prefs->rx_boosted_gain);
  radio_driver.setCADEnabled(prefs->cad_enabled);
  // RadioLib keeps ldroAuto across begin(); OTA forced it off. Re-enable the
  // normal automatic LDRO calculation, particularly for SF11/12 at 62.5 kHz.
  return radio.autoLDRO()==RADIOLIB_ERR_NONE;
}
static void requestEnter() {
#ifdef MESHCORE_DUAL_TRANSPORT
  if(connection_mode::pending())return;
#endif
  if(enabled||enter_pending)return;
  enter_pending=true;requested_at=millis();
}
static bool selectEntry(unsigned index) {
  if(index>=entry_count||!storage.local())return false;
  image.close();chosen=index;session=entries[index].session;have_session=true;
  frequency=session.frequency;
  if(!transport.begin(frequency)){message("Radio setup failed");return false;}
  scanFiles();screen=Screen::Files;notice[0]=0;dirty=true;return true;
}
static void chooseFile() {
  if(!have_session||!file_count||!image.open(files[selected])){message("Cannot open image / session missing");return;}
  const char* error=nullptr;
  if(!inspectImage(image,info,error)){image.close();message(error);return;}
  // A verified discovery record binds the selected image to the receiver board.
  uint8_t id[8];sessionId(session.key,id);
  for(unsigned i=0;i<seen_count;++i)if(seen[i].entry==int(chosen)&&!memcmp(id,seen[i].id,8)&&seen[i].board!=info.board){image.close();message("Image board does not match receiver");return;}
  screen=Screen::Confirm;dirty=true;
}
static void startSend() {
  frequency=session.frequency;
  if(!transport.begin(session.frequency)){message("Radio setup failed");return;}
  uint32_t id;do{id=esp_random();}while(!id);
  sender.allowFSK(fsk_enabled);
  if(!sender.begin(image,info,session,id)){message("Invalid transfer request");return;}
  transfer_clock.start(transferNowMs());screen=Screen::Sending;dirty=true;
}
static void discovery() {
  uint8_t packet[FRAME_MAX],id[8];uint32_t board_id;
  int n=transport.receive(packet,sizeof(packet));
  if(n<=0||!readBeacon(packet,size_t(n),frequency,board_id,id))return;
  int entry=-1;
  for(unsigned i=0;i<entry_count;++i)if(verifyBeacon(packet,size_t(n),entries[i].session)){entry=int(i);break;}
  unsigned pos=0;while(pos<seen_count&&memcmp(id,seen[pos].id,8))++pos;
  bool existing=pos<seen_count;
  if(!existing){
    if(seen_count==16){
      if(entry<0)return;
      pos=0;while(pos<seen_count&&seen[pos].entry>=0)++pos;
      if(pos==seen_count)return;
    }else ++seen_count;
    seen[pos]=Seen{};dirty=true;
  }
  // Do not replace a verified row with an unauthenticated packet of the same ID.
  if(existing&&seen[pos].entry>=0&&entry<0)return;
  if(!existing || lroundf(seen[pos].rssi)!=lroundf(transport.lastRSSI()) || seen[pos].entry!=entry)dirty=true;
  seen[pos].rssi=transport.lastRSSI();
  memcpy(seen[pos].id,id,8);seen[pos].board=board_id;seen[pos].entry=entry;seen[pos].last=millis();
}
static void cancelSend() {
  if(sender.active()) { sender.cancel(); transfer_clock.stop(transferNowMs()); }
}
static void events(Button::Event next,Button::Event select) {
  if(screen==Screen::USB){if(select==Button::Long)storage.reclaimDisconnected();return;}
  if(screen==Screen::Sending){if(select==Button::Long)cancelSend();return;}
  if(screen==Screen::Confirm){if(next!=Button::None){image.close();screen=Screen::Files;dirty=true;}else if(select==Button::Long)startSend();return;}
  if(screen==Screen::Frequency){
    static const unsigned positions[]={0,1,2,4,5,6,7,8,9};
    if(next==Button::Long){screen=Screen::Home;dirty=true;}
    else if(next==Button::Short){char& c=edit_frequency[positions[digit]];c=c=='9'?'0':c+1;dirty=true;}
    else if(select==Button::Short){digit=(digit+1)%9;dirty=true;}
    else if(select==Button::Long){uint32_t hz;if(parseFrequency(edit_frequency,hz)&&transport.begin(hz)){frequency=hz;seen_count=0;have_session=false;screen=Screen::Home;message("Discovery frequency saved");}else message("Frequency must be 863 to 928 MHz");}
    return;
  }
  if(screen==Screen::Format){if(next!=Button::None){screen=Screen::Home;dirty=true;}else if(select==Button::Long){image.close();bool ok=storage.format();scanFiles();screen=Screen::Home;message(ok?"Formatted":"Format failed: check full USB install");}return;}
  if(next==Button::None&&select==Button::None)return;
  dirty=true;
  if(screen==Screen::Result){screen=Screen::Home;return;}
  if(next==Button::Long){screen=Screen::Home;notice[0]=0;return;}
  if(screen==Screen::Targets||screen==Screen::Saved){
    unsigned count=screen==Screen::Targets?seen_count:entry_count;
    if(next==Button::Short&&count)selected=(selected+1)%count;
    if(select==Button::Short&&count){int e=screen==Screen::Targets?seen[selected].entry:int(selected);if(e<0)message("No key: arm via this companion");else if(!selectEntry(unsigned(e)))message("Storage unavailable: upload/format first");}
    return;
  }
  if(screen==Screen::Files){if(next==Button::Short&&file_count)selected=(selected+1)%file_count;else if(select==Button::Short)chooseFile();return;}
  if(next==Button::Short)home=(home+1)%menuSize;
  if(select==Button::Short){selected=0;notice[0]=0;switch(home){
    case 0:seen_count=0;if(transport.begin(frequency))screen=Screen::Targets;else message("Radio setup failed");break;
    case 1:screen=Screen::Saved;break;
    case 2:image.close();if(storage.exportUSB())screen=Screen::USB;else message("USB export failed: check/format storage");break;
    case 3:snprintf(edit_frequency,sizeof(edit_frequency),"%03u.%06u",unsigned(frequency/1000000),unsigned(frequency%1000000));digit=0;screen=Screen::Frequency;break;
    case 4:
      if(nv_ready&&nv.putBool("fsk",!fsk_enabled)==1){fsk_enabled=!fsk_enabled;message(fsk_enabled?"FSK boost enabled; probe before use":"FSK boost disabled");}
      else message("FSK setting not saved");break;
    case 5:screen=Screen::Format;break;
    case 6:leave_pending=true;requested_at=millis();break;
#ifdef HSM_OTA_CONTROLLER
    case 7:
      if (!hsmController.menuReady()) { message("First run hsm route <target>"); break; }
      // Restore the ordinary mesh before starting far-end commissioning.
      image.close();
      if (!restoreRadio()) { message("Mesh restore failed"); break; }
      enabled=have_session=false; memset(&session,0,sizeof(session));
      if (!startHsmMenu()) hsmController.reject("Check HSM route and settings");
      if (restore_ui) restore_ui();
      break;
#endif
  }}
}
void begin(NodePrefs* p,void (*restoreUI)()) {
  prefs=p;restore_ui=restoreUI;
  nv_ready=nv.begin("lora-sender",false);
#ifdef HSM_OTA_CONTROLLER
  hsm::live::RouteSettings stored;
  size_t bytes=nv_ready ? nv.getBytesLength("hsm-route") : 0;
  if (bytes && (bytes!=sizeof(stored) ||
      nv.getBytes("hsm-route",&stored,sizeof(stored))!=sizeof(stored))) stored.format=0;
  hsmController.configure([](const hsm::live::RouteSettings& s) {
    return nv_ready && nv.putBytes("hsm-route",&s,sizeof(s))==sizeof(s);
  },stored);
#endif
  fsk_enabled=nv_ready&&nv.getBool("fsk",false);
  if(nv_ready&&nv.getBytesLength("sessions")==sizeof(entries))nv.getBytes("sessions",entries,sizeof(entries));
  for(unsigned i=0;i<MAX_SESSIONS;++i)if(validEntry(entries[i]))entries[entry_count++]=entries[i];
  for(unsigned i=entry_count;i<MAX_SESSIONS;++i)entries[i]=Entry{};
  if(entry_count)frequency=entries[entry_count-1].session.frequency;
  pinMode(21,INPUT_PULLUP);pinMode(0,INPUT_PULLUP);
  next_button.update(digitalRead(0)==LOW,millis());select_button.update(digitalRead(21)==LOW,millis());
  storage.begin();scanFiles();
}
const char* notification(){return notice;}
bool active(){return enabled;}
bool transitioning(){return enter_pending||leave_pending;}
void sentCommand(const uint8_t peer[32],const char* text) {
  Pending p{};if(!track(p,peer,text,millis()))return;
  for(unsigned i=0;i<MAX_SESSIONS;++i)if(pending[i].active&&!memcmp(peer,pending[i].peer,32)){pending[i]=p;return;}
  pending[next_pending]=p;next_pending=(next_pending+1)%MAX_SESSIONS;
}
void receivedReply(const uint8_t peer[32],const char* name,const char* text) {
  Entry e{};bool matched=false;
  for(auto& p:pending)if(capture(p,peer,name,text,millis(),e)){matched=true;break;}
  if(!matched)return;
  const bool replacing=entry_count==MAX_SESSIONS;
  char replaced[32];
  chosen=storeCapturedSession(entries,entry_count,e,replaced,sizeof(replaced));
  frequency=e.session.frequency;
  // Eviction shifts saved indexes; old discovery rows and selections are stale.
  seen_count=0;have_session=false;
  const bool saved=persist();
  if(replacing && replaced[0]) {
    char text[96];
    snprintf(text,sizeof(text),saved?"OTA saved; replaced oldest: %s":
             "OTA captured; save failed; replaced in RAM: %s",replaced);
    message(text);
  } else message(saved?"OTA session captured and saved":"Session captured; NVS save failed");
}
#if defined(ESP32) && defined(Vision_Master_E290)
void prepareBatterySleep() {
  sender.cancel();
  image.close();
  storage.suspendForBatterySleep();
}
#endif
bool command(const char* text,char* reply,size_t cap) {
  if(strncmp(text,"ota ",4))return false;
  if(sharingCommand(text,reply,cap))return true;
  const char* result="Use ota sender [MHz], companion, status, targets, target N, freq MHz, cancel, forget all";
  if(!strcmp(text,"ota status")){
    snprintf(reply,cap,"mode=%s pending=%u sessions=%u freq=%.6f tx=%u/%u retries=%u storage=%s elapsed_s=%lu",enabled?"sender":"companion",enter_pending,entry_count,frequency/1000000.0,unsigned(sender.offset()),unsigned(sender.size()),unsigned(sender.retries()),storage.local()?"ready":storage.exported()?"USB":storage.available()?"unformatted":"missing",static_cast<unsigned long>(transfer_clock.elapsed(transferNowMs())/1000ULL));return true;
  }
  if(!strcmp(text,"ota cancel")){cancelSend();result="Cancel requested; session retained";}
  else if(!strcmp(text,"ota companion")){
    if(sender.active()||storage.exported())result="Cancel transfer or safely eject USB first";
    else {enter_pending=false;if(enabled){leave_pending=true;requested_at=millis();}result="Returning to companion";}
  }else if(sender.active()||screen==Screen::Confirm||storage.exported())result="Busy: cancel/back or safely eject USB first";
  else if(!strcmp(text,"ota sender")||!strncmp(text,"ota sender ",11)){
    uint32_t hz=frequency;if(text[10]&&!parseFrequency(text+11,hz))result="Invalid frequency (863..928 MHz)";
    else if(enabled){if(transport.begin(hz)){frequency=hz;seen_count=0;have_session=false;image.close();screen=Screen::Home;message("Discovery frequency changed");result="Sender ready";}else result="Radio setup failed";}
    else {frequency=hz;requestEnter();result="Entering sender after pending mesh TX completes";}
  }else if(!strncmp(text,"ota freq ",9)){
    uint32_t hz;if(!parseFrequency(text+9,hz))result="Invalid frequency (863..928 MHz)";
    else if(enabled&&!transport.begin(hz))result="Radio setup failed";
    else {frequency=hz;seen_count=0;have_session=false;image.close();screen=Screen::Home;dirty=true;result="Discovery frequency updated";}
  }else if(!strcmp(text,"ota targets")){
    size_t used=0;reply[0]=0;for(unsigned i=0;i<entry_count&&used+1<cap;++i){int n=snprintf(reply+used,cap-used,"%u:%.16s%s",i+1,entries[i].name,i+1<entry_count?"; ":"");if(n<0||size_t(n)>=cap-used)break;used+=size_t(n);}if(!entry_count)snprintf(reply,cap,"No saved sessions; arm a target through this companion");return true;
  }else if(!strncmp(text,"ota target ",11)){
    const char* n=text+11;result=enabled&&n[0]>='1'&&n[0]<='8'&&!n[1]&&selectEntry(unsigned(n[0]-'1'))?"Target selected; choose file on display":"Enter sender; select a valid saved target (1..8)";
  }else if(!strcmp(text,"ota forget all")){
    memset(entries,0,sizeof(entries));entry_count=0;have_session=false;seen_count=0;memset(&session,0,sizeof(session));for(auto& p:pending)p.active=false;
    result=persist()?"Saved OTA sessions removed":"RAM cleared; NVS erase failed";
  }
  snprintf(reply,cap,"%s",result);return true;
}
void loop(bool quiet) {
  uint32_t now=millis();
  auto next=next_button.update(digitalRead(0)==LOW,now);
  auto select=select_button.update(digitalRead(21)==LOW,now);
  if(!enabled){
    if(select==Button::Long)requestEnter();
    if(enter_pending&&uint32_t(now-requested_at)>30000){enter_pending=false;message("Mesh TX busy; sender entry cancelled");}
    if(enter_pending&&quiet&&uint32_t(now-requested_at)>500){
      enter_pending=false;enabled=true;screen=Screen::Home;seen_count=0;dirty=true;
      display.turnOn();
      if(!transport.begin(frequency)){message("OTA radio init failed; return to companion");}
      else if(!notice[0])message("Companion paused; USB CLI available");
    }else return;
  }else events(next,select);
  if (!enabled) return;
  if(leave_pending&&uint32_t(now-requested_at)>500){
    leave_pending=false;image.close();
    if(restoreRadio()){enabled=false;have_session=false;memset(&session,0,sizeof(session));if(restore_ui)restore_ui();return;}
    message("Mesh radio restore failed; retry exit");
  }
  if(storage.pollEject()){scanFiles();screen=Screen::Home;message(storage.local()?"USB ejected; files reloaded":"FAT mount failed; format/check storage");}
  if(!sender.active()||!sender.waiting())transport.sampleNoise();
  if(screen==Screen::Sending){
    // Render at a safe boundary BEFORE starting the next packet exchange.
    // Never block on the e-paper panel while an ACK is outstanding.
    if(sender.active()&&!sender.waiting()&&(dirty||uint32_t(millis()-last_paint)>=5000))paint();
    if(sender.active()&&!sender.waiting())transport.sampleNoise();
    sender.tick(transport);
    if(!sender.active()){
      transfer_clock.stop(transferNowMs());
      image.close();screen=Screen::Result;message(sender.state()==Sender::State::Complete?"Transfer complete":sender.error());
    }else if(!sender.waiting()&&uint32_t(millis()-last_paint)>=5000)dirty=true;
  }else if(screen==Screen::Targets)discovery();
  // Refresh the idle noise estimate, without repainting on every sample.
  if(screen!=Screen::Sending&&screen!=Screen::Result&&uint32_t(millis()-last_paint)>=2000)dirty=true;
  if(dirty&&(!sender.active()||!sender.waiting()))paint();
}
}
#endif
