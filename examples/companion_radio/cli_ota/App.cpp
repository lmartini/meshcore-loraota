// SPDX-License-Identifier: MIT
#if defined(MESHCORE_NRF_CLI_OTA) || defined(HSM_V4_OTA)
#include "../lora_ota/App.h"
#include "../lora_ota/Sessions.h"
#include "../lora_ota/SessionCache.h"
#include "../lora_ota/TransferClock.h"
#include "../lora_ota/SessionToken.h"
#include <helpers/CompanionNodePrefs.h>
#include "../DataStore.h"
#ifdef HSM_V4_OTA
#include <target.h>
#include "../lora_ota/Compact.h"
#else
#include "Storage.h"
#include "Settings.h"
#include <Adafruit_nRFCrypto.h>
#endif
#include <target.h>
#include <math.h>
#include <stdio.h>
#include <strings.h>
#ifdef MESHCORE_OTA_STACK_DEBUG
#include <FreeRTOS.h>
#include <task.h>
#endif
#ifdef THINKNODE_M1
#include "../../simple_sensor/lora_sender/Buttons.h"
#endif
#include "../lora_ota/TransferDisplay.h"
#include "../lora_ota/QuietReturn.h"
extern RADIO_CLASS radio;
extern DataStore store;
namespace companion_ota {
using namespace lora_sender;
static NodePrefs* prefs=nullptr;
static void (*restore_ui)()=nullptr;
#ifdef HSM_V4_OTA
static Preferences nv;
#else
static CliSettings nv;
#endif
static Storage storage;
static FileImage image;
static bool fsk_enabled=false,nv_ready=false,enabled=false,enter_pending=false,leave_pending=false,dirty=true;
static uint32_t requested_at=0,frequency=912000000,last_paint=0;
static TransferClock transfer_clock;
static QuietReturn quietReturn;
static uint64_t transferNowMs(){static uint32_t last=millis();static uint64_t total=last;
 uint32_t now=millis();total+=uint32_t(now-last);last=now;return total;}
static Entry entries[MAX_SESSIONS]{};
static Pending pending[MAX_SESSIONS]{};
static unsigned entry_count=0,chosen=0,next_pending=0;
static Sender sender;
static ImageInfo info{};
static Session session{};
static bool have_session=false;
struct Seen {uint8_t id[8];uint32_t board,last;int entry;float rssi;};
static Seen seen[16]{};
static unsigned seen_count=0;
static char notice[96]="",selected_file[49]="";
enum class Screen {Home,Confirm,Sending,Result};
static Screen screen=Screen::Home;
static bool upload_active=false;
#ifndef HSM_V4_OTA
static OTAFile upload_file{QSPIFlash};
static uint32_t upload_size=0,upload_offset=0;
static uint8_t upload_sha[32];
static char upload_name[49]="";
#endif

#ifdef HSM_V4_OTA
static constexpr int senderPower=LORA_TX_POWER;
#else
static constexpr int senderPower=22;
#endif
class SharedRadio: public Transport {
  float last_rssi = 0, noise_samples[16]{};
  bool ready=false, have_rssi=false, fsk_mode=false;
  uint32_t tuned_hz=912000000;
  unsigned noise_count=0, noise_next=0;
  uint32_t rx_started=0, noise_at=0;
public:
  bool configureFSK() override {
    ready=false;fsk_mode=true;have_rssi=false;noise_count=noise_next=0;radio.clearDio1Action();
#if defined(SX126X_RXEN) && defined(SX126X_TXEN)
    radio.setRfSwitchPins(SX126X_RXEN,SX126X_TXEN);
#endif
    uint8_t sync[]={0x4d,0x43,0x4f,0x54};
    if(radio.beginFSK(tuned_hz/1000000.0f,300.0f,75.0f,467.0f,senderPower,256,SX126X_DIO3_TCXO_VOLTAGE,false)!=0||
       radio.setDio2AsRfSwitch(true)!=0||radio.setCurrentLimit(140)!=0||
       radio.setDataShaping(RADIOLIB_SHAPING_0_5)!=0||radio.setSyncWord(sync,4)!=0||
       radio.variablePacketLengthMode(255)!=0||radio.setCRC(2,0xffff,0x1021,false)!=0||
       radio.setWhitening(true,0x01ff)!=0||radio.setRxBoostedGainMode(true)!=0||
       radio.SX1262::startReceive()!=0)return false;
    fsk_mode=true;ready=true;rx_started=noise_at=millis();return true;
  }
  bool adaptive() const override { return true; }
  bool configure(uint8_t sf,uint8_t bw,uint8_t cr) override {
    // Sender policy emits only the four supported LoRa speed levels.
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
  bool listening() const { return ready; }
  bool begin(uint32_t hz) {
    tuned_hz=hz;fsk_mode=false;
    ready=have_rssi=false;noise_count=noise_next=0;
    radio.clearDio1Action();
    if(radio.begin(hz/1000000.0f,250,7,5,0x12,senderPower,12,SX126X_DIO3_TCXO_VOLTAGE,false)!=RADIOLIB_ERR_NONE)return false;
#if defined(SX126X_RXEN) && defined(SX126X_TXEN)
    radio.setRfSwitchPins(SX126X_RXEN,SX126X_TXEN);
#endif
    ready=radio.setDio2AsRfSwitch(true)==0&&radio.setCurrentLimit(140)==0&&radio.setCRC(2)==0&&
      radio.explicitHeader()==0&&radio.invertIQ(false)==0&&radio.forceLDRO(false)==0&&
      radio.setRxBoostedGainMode(true)==0&&radio.SX1262::startReceive()==0;
    rx_started=noise_at=millis();return ready;
  }
  bool send(const uint8_t* p,size_t n) override {
    if(radio.standby()!=0)return false;
#ifdef HSM_V4_OTA
    board.onBeforeTransmit();
#endif
    if(radio.startTransmit(p,n)!=0){
#ifdef HSM_V4_OTA
      board.onAfterTransmit();
#endif
      return false;
    }
    uint32_t start=millis();
    while(!digitalRead(P_LORA_DIO_1)) {
      if(uint32_t(millis()-start)>1000){
        radio.finishTransmit();
#ifdef HSM_V4_OTA
        board.onAfterTransmit();
#endif
        return false;
      }
      delayMicroseconds(20);
    }
    ready=radio.finishTransmit()==0;
#ifdef HSM_V4_OTA
    board.onAfterTransmit();
#endif
    ready=ready&&radio.SX1262::startReceive()==0;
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
#include "../lora_ota/TransferDisplay.inc"

static void message(const char* s){snprintf(notice,sizeof(notice),"%s",s);dirty=true;}
static bool persist() {
  if(!nv_ready)return false;
  return nv.putBytes("sessions",entries,sizeof(entries))==sizeof(entries);
}
#include "../lora_ota/SessionSharing.inc"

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

static void discovery() {
  uint8_t packet[FRAME_MAX],id[8];uint32_t board_id;
  int n=transport.receive(packet,sizeof(packet));
  if(n<=0||!readBeacon(packet,size_t(n),frequency,board_id,id))return;
  quietReturn.heard(millis()); // Also count unpaired receivers and a full list.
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
  } else message(saved?"OTA session captured and saved":"Session captured; settings save failed");
}
#ifdef HSM_V4_OTA
#include "../lora_ota/Compact.inc"
#else
#include "Upload.inc"
#endif
static void cancelSend(){
  if(sender.active()){sender.cancel();transfer_clock.stop(transferNowMs());screen=Screen::Result;dirty=true;}
  image.close();if(screen==Screen::Confirm)screen=Screen::Home;
}
static void speed(char* text,size_t cap){
  unsigned s=sender.speedLevel();
  if(s==4)snprintf(text,cap,"GFSK 300k");else snprintf(text,cap,"SF%u BW%u",s==0?7:s==1?6:5,s==3?500:250);
}
#ifdef THINKNODE_M1
static void m1Paint();
static void m1Enter();
static void m1Poll();
static bool m1_redraw=false;
#endif
static void paint(){
#ifdef THINKNODE_M1
  m1Paint();
#else
  display.turnOn();display.startFrame();display.setTextSize(1);display.setColor(UIColor::primary_txt);
#ifdef HSM_V4_OTA
  const char* control="Wi-Fi CLI";
  bool tiny=false; int step=10;
#else
  const char* control="BLE / USB CLI ready";
  bool tiny=display.height()<64;int step=tiny?10:18;
#endif
  auto line=[&](unsigned row,const char* text){
    char clipped[96];snprintf(clipped,sizeof(clipped),"%s",text);
    size_t n=strlen(clipped);while(n&&display.getTextWidth(clipped)>display.width())clipped[--n]=0;
    if(int(row)*step+step<=display.height())display.drawTextLeftAlign(0,row*step,clipped);
  };
  char text[96],rate[24],rssi[12]="--",noise[12]="--";speed(rate,sizeof(rate));
  if(transport.hasRSSI())snprintf(rssi,sizeof(rssi),"%ld",lroundf(transport.lastRSSI()));
  if(transport.hasNoise())snprintf(noise,sizeof(noise),"%ld",lroundf(transport.noiseFloor()));
  uint32_t total=sender.size(),done=sender.offset()>total?total:sender.offset(),pct=total?uint64_t(done)*100/total:0;
  bool tx=screen==Screen::Sending||screen==Screen::Result;
  if(tiny){
    snprintf(text,sizeof(text),"OTA %.1f",frequency/1000000.0);
    if(tx)snprintf(text,sizeof(text),"%s %lu%%",screen==Screen::Result?(sender.state()==Sender::State::Complete?"Done":"Aborted"):"OTA",(unsigned long)pct);
    line(0,text);line(1,tx?rate:"BLE/USB CLI");snprintf(text,sizeof(text),"R%s N%s",rssi,noise);line(2,text);
    if(tx)snprintf(text,sizeof(text),"%luK/%luK r%lu",(unsigned long)(done/1024),(unsigned long)(total/1024),(unsigned long)sender.retries());
    else snprintf(text,sizeof(text),"%u seen %u keys",seen_count,entry_count);line(3,text);
  }else{
    snprintf(text,sizeof(text),"OTA %.3f MHz",frequency/1000000.0);line(0,text);
    snprintf(text,sizeof(text),"R:%s N~:%s dBm",rssi,noise);line(1,text);
    line(2,screen==Screen::Result?(sender.state()==Sender::State::Complete?"Transfer complete":"Transfer aborted"):tx?rate:control);
    if(tx){
      snprintf(text,sizeof(text),"Sent %lu B %lu%%",(unsigned long)done,(unsigned long)pct);line(3,text);
      snprintf(text,sizeof(text),"Left %lu B",(unsigned long)(total-done));line(4,text);
      uint32_t sec=transfer_clock.elapsed(transferNowMs())/1000;
      snprintf(text,sizeof(text),"%lum%02lus retry:%lu",(unsigned long)(sec/60),(unsigned long)(sec%60),(unsigned long)sender.retries());line(5,text);
    }else {snprintf(text,sizeof(text),"%u beacons / %u keys",seen_count,entry_count);line(3,text);line(4,have_session?entries[chosen].name:"ota targets / target N");line(5,notice);}
    line(6,tx?"ota progress / cancel":"ota help");
  }
  display.endFrame();last_paint=millis();dirty=false;
#endif
}
bool command(const char* text,char* reply,size_t cap){
  if(strncmp(text,"ota ",4))return false;
#ifdef MESHCORE_OTA_STACK_DEBUG
  if(!strcmp(text,"ota stack")){
    snprintf(reply,cap,"loop_stack_min_free_bytes=%lu",
      (unsigned long)(uxTaskGetStackHighWaterMark(nullptr)*sizeof(StackType_t)));
    return true;
  }
#endif
#ifdef HSM_V4_OTA
  if((!enabled || !strncmp(text,"ota put ",8) || !strncmp(text,"ota remove ",11)) &&
      imageAdmin(text,reply,cap))return true;
#else
  if(uploadCommand(text,reply,cap))return true;
#endif
  if(sharingCommand(text,reply,cap))return true;
  const char* result="ERR unknown OTA command; ota help [2|3|4]";
  if(!strcmp(text,"ota help"))result="ota sender [MHz], companion, status, progress, rf, error, cancel; ota help 2/3/4";
  else if(!strcmp(text,"ota help 2"))result="ota targets [N], target N, beacons [N], files, file N, select NAME.bin, send, fsk on|off, freq MHz";
  else if(!strcmp(text,"ota help 3"))result="ota storage, image NAME, remove NAME, put begin NAME SIZE SHA256, put data OFFSET HEX, put end|abort|status";
  else if(!strcmp(text,"ota help 4"))result="ota session MHz KEY, export N, import TOKEN, save, load, listen N|off, pending, accept, reject, forget all";
  else if(!strcmp(text,"ota status")){
    snprintf(reply,cap,"mode=%s pending=%u state=%u sessions=%u freq=%.6f storage=%s fsk=%u",enabled?"sender":"companion",transitioning(),unsigned(sender.state()),entry_count,frequency/1000000.0,storage.local()?"ready":"missing",fsk_enabled);return true;
  }else if(!strcmp(text,"ota progress")){
    uint32_t total=sender.size(),done=sender.offset()>total?total:sender.offset();
    snprintf(reply,cap,"tx=%lu remaining=%lu total=%lu pct=%lu retries=%lu elapsed_s=%lu",(unsigned long)done,(unsigned long)(total-done),(unsigned long)total,(unsigned long)(total?uint64_t(done)*100/total:0),(unsigned long)sender.retries(),(unsigned long)(transfer_clock.elapsed(transferNowMs())/1000));return true;
  }else if(!strcmp(text,"ota rf")){
    char rate[24],rssi[12]="--",noise[12]="--";speed(rate,sizeof(rate));
    if(transport.hasRSSI())snprintf(rssi,sizeof(rssi),"%ld",lroundf(transport.lastRSSI()));
    if(transport.hasNoise())snprintf(noise,sizeof(noise),"%ld",lroundf(transport.noiseFloor()));
    snprintf(reply,cap,"%s RSSI=%s noise~=%s dBm retries=%lu",rate,rssi,noise,(unsigned long)sender.retries());return true;
  }else if(!strcmp(text,"ota error"))result=sender.error()&&*sender.error()?sender.error():"No transfer error";
  else if(!strcmp(text,"ota cancel")){if(!enabled)enter_pending=false;cancelSend();result="OK cancelled; session retained";}
  else if(!strcmp(text,"ota send")){
    if(!enabled||screen!=Screen::Confirm||upload_active)result="ERR select a target and image first";
    else if(!transport.begin(session.frequency))result="ERR radio setup failed";
    else {
      uint32_t id=0;
#ifdef HSM_V4_OTA
      id=esp_random();
      if(!id)result="ERR random generator failed";
#else
      if(!nRFCrypto.Random.generate(reinterpret_cast<uint8_t*>(&id),sizeof(id))||!id)result="ERR random generator failed";
#endif
      else {sender.allowFSK(fsk_enabled);
        if(!sender.begin(image,info,session,id))result="ERR invalid transfer request";
        else {directTimer.active=false;transfer_clock.start(transferNowMs());screen=Screen::Sending;dirty=true;result="OK transfer started";}
      }
    }
  }else if(sender.active()||upload_active||screen==Screen::Confirm||transitioning())result="ERR busy: ota cancel or ota put abort first";
  else if(!strcmp(text,"ota companion")){
    if(enabled){leave_pending=true;requested_at=millis();}result="OK returning to companion";
  }else if(!strcmp(text,"ota sender")||!strncmp(text,"ota sender ",11)){
    uint32_t hz=frequency;
    if(text[10]&&!parseFrequency(text+11,hz))result="ERR frequency must be 863..928 MHz";
    else if(enabled&&!transport.begin(hz))result="ERR radio setup failed";
    else {frequency=hz;seen_count=0;have_session=false;image.close();screen=Screen::Home;
      if(!enabled){enter_pending=true;requested_at=millis();}dirty=true;result="OK sender requested; BLE CLI stays connected";}
  }else if(!strncmp(text,"ota freq ",9)){
    uint32_t hz;if(!parseFrequency(text+9,hz))result="ERR frequency must be 863..928 MHz";
    else if(enabled&&!transport.begin(hz))result="ERR radio setup failed";
    else {frequency=hz;seen_count=0;have_session=false;image.close();screen=Screen::Home;dirty=true;result="OK frequency changed";}
  }else if(!strcmp(text,"ota targets")){
    snprintf(reply,cap,"sessions=%u; ota targets N for details; ota target N to select",entry_count);return true;
  }else if(!strncmp(text,"ota targets ",12)){
    unsigned n;if(!shareNumber(text+12,n)||!n||n>entry_count)result="ERR invalid session index";
    else {auto& e=entries[n-1];snprintf(reply,cap,"%u: %s %.6f MHz",n,e.name,e.session.frequency/1000000.0);return true;}
  }else if(!strncmp(text,"ota target ",11)){
    unsigned n;if(!enabled||!shareNumber(text+11,n)||!n||n>entry_count)result="ERR enter sender; choose saved target 1..8";
    else if(!transport.begin(entries[n-1].session.frequency))result="ERR radio setup failed";
    else {chosen=n-1;session=entries[chosen].session;frequency=session.frequency;have_session=true;image.close();screen=Screen::Home;dirty=true;result="OK target selected; ota select NAME.bin";}
  }else if(!strcmp(text,"ota beacons")){
    snprintf(reply,cap,"beacons=%u; ota beacons N for RSSI/board/session; discovery runs in sender mode",seen_count);return true;
  }else if(!strncmp(text,"ota beacons ",12)){
    unsigned n;if(!shareNumber(text+12,n)||!n||n>seen_count)result="ERR invalid beacon index";
    else {auto& s=seen[n-1];snprintf(reply,cap,"%u: id=%02x%02x%02x%02x board=%lu RSSI=%ld dBm age=%lus target=%d",n,s.id[0],s.id[1],s.id[2],s.id[3],(unsigned long)s.board,lroundf(s.rssi),(unsigned long)((millis()-s.last)/1000),s.entry+1);return true;}
  }else if(!strcmp(text,"ota files")){fileCommand(0,reply,cap);return true;}
  else if(!strncmp(text,"ota file ",9)){
    unsigned n;if(!shareNumber(text+9,n)||!n)result="ERR use ota file N";else {fileCommand(n,reply,cap);return true;}
  }else if(!strncmp(text,"ota select ",11)){
    if(!enabled||!have_session)result="ERR enter sender and select target first";
    else if(!filename(text+11)||!image.open(text+11))result="ERR invalid/missing image";
    else {
      const char* error=nullptr;bool ok=inspectImage(image,info,error);uint8_t id[8];sessionId(session.key,id);
      for(unsigned i=0;i<seen_count&&ok;++i)if(seen[i].entry==int(chosen)&&!memcmp(id,seen[i].id,8)&&seen[i].board!=info.board){ok=false;error="Image board does not match receiver";}
      if(!ok){image.close();result=error?error:"ERR image inspection failed";}
      else {strcpy(selected_file,text+11);screen=Screen::Confirm;dirty=true;
        snprintf(reply,cap,"Ready: %s board=%lu size=%lu; ota send = overwrite",selected_file,(unsigned long)info.board,(unsigned long)info.size);return true;}
    }
  }else if(!strcmp(text,"ota fsk on")||!strcmp(text,"ota fsk off")){
    bool value=!strcmp(text,"ota fsk on");
    if(nv_ready&&nv.putBool("fsk",value)==1){fsk_enabled=value;result="OK FSK preference saved";}else result="ERR FSK preference not saved";
  }else if(!strncmp(text,"ota image ",10)){
    FileImage check;ImageInfo verified{};const char* error=nullptr;
    if(!filename(text+10)||!check.open(text+10)||!inspectImage(check,verified,error))result="ERR invalid/missing image";
    else {char hash[65];for(unsigned i=0;i<32;++i)snprintf(hash+2*i,3,"%02x",verified.sha[i]);
      snprintf(reply,cap,"size=%lu board=%lu sha256=%s",(unsigned long)verified.size,(unsigned long)verified.board,hash);check.close();return true;}
    check.close();
  }else if(!strcmp(text,"ota storage")){
#ifdef HSM_V4_OTA
    return imageAdmin(text,reply,cap);
#else
    if(!storage.local()){snprintf(reply,cap,"QSPI=missing; existing filesystem unavailable");return true;}
    snprintf(reply,cap,"QSPI=%s used=%luKB total=%luKB; images=/ota; companion data preserved",storage.local()?"ready":"missing",(unsigned long)store.getStorageUsedKb(),(unsigned long)store.getStorageTotalKb());return true;
  }else if(!strncmp(text,"ota remove ",11)){
    if(!filename(text+11))result="ERR invalid image filename";
    else {char path[80];snprintf(path,sizeof(path),"/ota/%s",text+11);result=QSPIFlash.remove(path)?"OK image removed":"ERR image removal failed";}
#endif
  }else if(!strncmp(text,"ota session ",12)){
    Entry e{};if(!parseSession(text+4,e.session))result="ERR use ota session MHz 32_HEX_DIGITS";
    else {sessionId(e.session.key,e.peer);snprintf(e.name,sizeof(e.name),"Manual-%02x%02x",e.peer[0],e.peer[1]);result=importSession(e);}
  }else if(!strcmp(text,"ota forget all")){
    static const Entry empty[MAX_SESSIONS]{};
    if(commitSessions(empty,0)){for(auto& p:pending)p.active=false;result="OK saved sessions removed";}else result="ERR sessions not erased";
  }
  snprintf(reply,cap,"%s",result);return true;
}
#ifdef THINKNODE_M1
#include "M1UI.inc"
#endif
void begin(NodePrefs* p,void (*restoreUI)()){
  progress.begin(renderProgress);
  prefs=p;restore_ui=restoreUI;nv_ready=nv.begin("lora-sender",false);
  fsk_enabled=nv_ready&&nv.getBool("fsk",false);
  if(nv_ready&&nv.getBytesLength("sessions")==sizeof(entries))nv.getBytes("sessions",entries,sizeof(entries));
  for(unsigned i=0;i<MAX_SESSIONS;++i)if(validEntry(entries[i]))entries[entry_count++]=entries[i];
  for(unsigned i=entry_count;i<MAX_SESSIONS;++i)entries[i]=Entry{};
  if(entry_count)frequency=entries[entry_count-1].session.frequency;
  storage.begin();
#ifdef HSM_V4_OTA
  compactBegin();
#endif
}
#include "../lora_ota/AfterTransfer.inc"
void loop(bool quiet){
  transferNowMs();uint32_t now=millis();
  if(!enabled){
    if(enter_pending&&uint32_t(now-requested_at)>30000){enter_pending=false;message("Mesh busy; sender entry cancelled");}
    if(!enter_pending||!quiet||uint32_t(now-requested_at)<500)return;
    enter_pending=false;enabled=true;screen=Screen::Home;seen_count=0;dirty=true;
#ifdef THINKNODE_M1
    m1Enter();
#endif
    message(transport.begin(frequency)?"Companion radio paused":"Radio init failed; ota companion");
  }
#ifdef THINKNODE_M1
  m1Poll(); // Normal UITask is suspended while OTA owns the display/radio.
  now=millis(); // Button actions may have scheduled a transition during this poll.
#endif
  if ((automaticReturn() || (leave_pending && uint32_t(now-requested_at)>=500)) && progress.release()) {
    quietReturn.cancel();
    leave_pending=false;image.close();
    if(restoreRadio()){enabled=false;have_session=false;memset(&session,0,sizeof(session));if(restore_ui)restore_ui();return;}
    message("Radio restore failed; retry ota companion");
  }
  uint32_t interval=display.isEink()?5000:1000;
  if(screen==Screen::Sending){
    if(sender.active()&&!sender.waiting())transport.sampleNoise();
    sender.tick(transport);
    if(sender.active())directProgress(selected_file);
    if(!sender.active())finishDirect();
  }else if(screen!=Screen::Confirm){
    if(!quietReturn.active())discovery();
    transport.sampleNoise();
  }
  if(screen==Screen::Sending || !progress.release()) return;
#ifdef THINKNODE_M1
  // Menu updates resume after the last progress frame.
  if(screen!=Screen::Sending&&dirty&&
     (m1_redraw||uint32_t(millis()-last_paint)>=interval))paint();
#else
  if(screen!=Screen::Sending&&(dirty||screen!=Screen::Result)&&uint32_t(millis()-last_paint)>=interval)paint();
#endif
}
}
#endif
