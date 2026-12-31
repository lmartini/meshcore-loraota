#ifdef MESHCORE_WIO_L1_OTA
// SPDX-License-Identifier: MIT
#include "../lora_ota/App.h"
#include "Port.h"
#ifdef HSM_FILE_SOURCE
#include "../lora_ota/Compact.h"
#endif
#include "../lora_ota/Sessions.h"
#include "../lora_ota/SessionCache.h"
#include "../lora_ota/TransferClock.h"
#include <Adafruit_nRFCrypto.h>
#include <math.h>
#include <helpers/CompanionNodePrefs.h>
#include "Storage.h"
#include "../../simple_sensor/lora_sender/Buttons.h"
#include <target.h>
#include "Settings.h"
#include <strings.h>
#include <stdio.h>
#include "../lora_ota/SessionToken.h"

extern RADIO_CLASS radio;
namespace companion_ota {
using namespace lora_sender;
static NodePrefs* prefs=nullptr;
static void (*restore_ui)()=nullptr;
static WioSettings nv;
static bool fsk_enabled=false;
static bool nv_ready=false,enabled=false,enter_pending=false,leave_pending=false,dirty=true;
static uint32_t requested_at=0,frequency=912000000,last_paint=0;
static TransferClock transfer_clock;
// Called every main loop, also in companion mode, to extend millis across wrap.
static uint64_t transferNowMs(){static uint32_t last=millis();static uint64_t total=last;
  uint32_t now=millis();total+=uint32_t(now-last);last=now;return total;}
static Entry entries[MAX_SESSIONS]{};
static Pending pending[MAX_SESSIONS]{};
static unsigned entry_count=0,chosen=0,next_pending=0;
static Button next_button,select_button,up_button,back_button,right_button,menu_button;
static Sender sender;
static ImageInfo info{};
static Session session{};
static bool have_session=false;
struct Seen { uint8_t id[8]; uint32_t board,last; int entry; float rssi; };
static Seen seen[16]{};
static unsigned seen_count=0;
static char notice[96]="",files[32][256];
static unsigned file_scroll=0;
static unsigned file_count=0,selected=0,home=0,digit=0;
static char edit_frequency[11];
enum class Screen { Home, Targets, Saved, Files, Confirm, Sending, Result, USB, Frequency, Format };
static Screen screen=Screen::Home;
static const char* items[]={"Find receivers","Saved sessions","USB file transfer","Frequency","FSK boost","Format storage","Return to companion"};
class FileImage:public ImageReader {
  File32 file;uint32_t bytes=0;
public:
  bool open(const char* name){
    close();if(!storage.local()||!file.open(storage.volume(),name,O_RDONLY))return false;
    uint32_t n=file.fileSize();if(n<8||n>MAX_IMAGE_SIZE){close();return false;}bytes=n;return true;
  }
  void close(){file.close();bytes=0;}
  uint32_t size()const override{return bytes;}
  bool read(uint32_t o,uint8_t* b,size_t n)override{
    return storage.local()&&file&&o<=bytes&&n<=bytes-o&&(file.curPosition()==o||file.seekSet(o))&&file.read(b,n)==int(n);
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
    ready=false;fsk_mode=true;have_rssi=false;noise_count=noise_next=0;radio.clearDio1Action();
    uint8_t sync[]={0x4d,0x43,0x4f,0x54};
    if(radio.beginFSK(tuned_hz/1000000.0f,300.0f,75.0f,467.0f,22,256,1.8f,false)!=0||
       (radio.setRfSwitchPins(SX126X_RXEN,SX126X_TXEN),radio.setDio2AsRfSwitch(true))!=0||radio.setCurrentLimit(140)!=0||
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
  bool begin(uint32_t hz) {
    tuned_hz=hz;fsk_mode=false;
    ready=have_rssi=false;noise_count=noise_next=0;
    radio.clearDio1Action();
    if(radio.begin(hz/1000000.0f,250,7,5,0x12,22,12,1.8f,false)!=RADIOLIB_ERR_NONE)return false;
    radio.setRfSwitchPins(SX126X_RXEN,SX126X_TXEN);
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
#include "../lora_ota/SessionSharing.inc"
static void scanFiles() {
  file_count=selected=file_scroll=0;
  if(!storage.local())return;
  File32 dir,file;if(!dir.openRoot(storage.volume()))return;
  while(file.openNext(&dir,O_RDONLY)){
    char name[256]{};size_t n=file.getName(name,sizeof(name));
    if(!n||n>=sizeof(name)){file.close();continue;}
    if(!file.isDir()&&n>=5&&n<sizeof(files[0])&&name[0]!='.'&&!strcasecmp(name+n-4,".bin")&&file_count<32)strcpy(files[file_count++],name);
    file.close();
  }dir.close();
  qsort(files,file_count,sizeof(files[0]),[](const void* a,const void* b){return strcasecmp((const char*)a,(const char*)b);});
}
#ifdef HSM_FILE_SOURCE
static bool upload_active=false;
#include "../lora_ota/Compact.inc"
#endif
static constexpr unsigned LIST_ROWS=4;
// paint() uses the OLED's fixed 6-pixel character cells at text size 1.
// getTextWidth() measures wrapped bounds, so a long string can appear to fit.
// Clip before drawing: never allow a device name to wrap onto the speed row.
static void line(int y,const char* s,int width=128){
  char row[128/6+1]{};
  unsigned columns=width>0?unsigned(width)/6:0;
  if(columns>sizeof(row)-1)columns=sizeof(row)-1;
  display.translateUTF8ToBlocks(row,s,columns+1);
  display.drawTextLeftAlign(0,y,row);
}
// Bounded viewport: never pass an entire long filename to the ellipsis renderer.
// Keep the original bytes for opening; unsupported display characters become '?'.
static void filenameLine(int y,const char* name,unsigned offset,bool selectedRow){
  char row[24]{};
  const size_t len=strlen(name);
  if(offset>len)offset=len;
  row[0]=selectedRow?'>':' ';
  unsigned out=1;
  while(offset<len&&out<sizeof(row)-1){
    const unsigned char c=static_cast<unsigned char>(name[offset++]);
    row[out++]=(c>=32&&c<127)?char(c):'?';
    row[out]=0;
    if(display.getTextWidth(row)>128){row[--out]=0;break;}
  }
  line(y,row);
}
static void paint(){
  last_paint=millis();display.turnOn();display.startFrame();display.setTextSize(1);display.setColor(UIColor::primary_txt);
  char text[128],noise[10]="--",signal[10]="--";
  if(transport.hasNoise())snprintf(noise,sizeof(noise),"%ld",lroundf(transport.noiseFloor()));
  if(transport.hasRSSI())snprintf(signal,sizeof(signal),"%ld",lroundf(transport.lastRSSI()));
  snprintf(text,sizeof(text),"OTA %.6f %s%u",frequency/1000000.0,sender.speedLevel()==4?"FSK":"L",unsigned(sender.speedLevel()));line(0,text);
  snprintf(text,sizeof(text),"R:%s N~:%s dBm",signal,noise);line(8,text);
  switch(screen){
    case Screen::Home:
      for(unsigned i=home/LIST_ROWS*LIST_ROWS;i<7&&i<home/LIST_ROWS*LIST_ROWS+LIST_ROWS;++i){
        snprintf(text,sizeof(text),"%c%s%s",home==i?'>':' ',items[i],i==4?(fsk_enabled?":ON":":OFF"):"");line(18+9*(i%LIST_ROWS),text);}
      line(56,notice[0]?notice:"Up/Dn move; press OK");break;
    case Screen::Targets:case Screen::Saved:{
      unsigned count=screen==Screen::Targets?seen_count:entry_count;
      if(!count)line(27,screen==Screen::Targets?"Listening...":"No saved sessions");
      for(unsigned i=selected/LIST_ROWS*LIST_ROWS;i<count&&i<selected/LIST_ROWS*LIST_ROWS+LIST_ROWS;++i){
        if(screen==Screen::Saved)snprintf(text,sizeof(text),"%c%u %s",i==selected?'>':' ',i+1,entries[i].name);
        else{auto& s=seen[i];snprintf(text,sizeof(text),"%c%02x%02x %s",i==selected?'>':' ',s.id[0],s.id[1],s.entry<0?"NO KEY":entries[s.entry].name);}
        int y=18+9*(i%LIST_ROWS);
        if(screen==Screen::Targets){char rssi[12];snprintf(rssi,sizeof(rssi),"%ld",lroundf(seen[i].rssi));
          int w=display.getTextWidth(rssi);line(y,text,124-w);display.drawTextRightAlign(128,y,rssi);
        }else line(y,text);
      }line(56,notice[0]?notice:"Press OK; BTN back");break;
    }
    case Screen::Files:
      if(!file_count)line(27,"No .bin files on USB");
      for(unsigned i=selected/LIST_ROWS*LIST_ROWS;i<file_count&&i<selected/LIST_ROWS*LIST_ROWS+LIST_ROWS;++i){
        filenameLine(18+9*(i%LIST_ROWS),files[i],i==selected?file_scroll:0,i==selected);}
      snprintf(text,sizeof(text),"%u/%u L/R pan BTN back",file_count?selected+1:0,file_count);
      line(56,text);break;
    case Screen::Confirm:
      line(18,entries[chosen].name);filenameLine(27,files[selected],file_scroll,true);
      snprintf(text,sizeof(text),"Board %u %u B",unsigned(info.board),unsigned(info.size));line(36,text);
      line(45,"Overwrites; no undo");line(56,notice[0]?notice:"Hold press 2s: send");break;
    case Screen::Sending:{
      line(18,entries[chosen].name);
//      snprintf(text,sizeof(text),"%u%%  speed %u",unsigned(sender.size()?sender.offset()*100/sender.size():0),unsigned(sender.speedLevel()));line(27,text);
//      snprintf(text,sizeof(text),"Tx:%u/%u B",unsigned(sender.offset()),unsigned(sender.size()));line(36,text);
	const unsigned speed = sender.speedLevel();

	if (speed == 4) {
	  snprintf(text, sizeof(text), "GFSK 300k BW467");
	} else {
       	snprintf(text, sizeof(text), "SF%u BW%u CR4/5",
	           speed == 0 ? 7 : speed == 1 ? 6 : 5,
	           speed == 3 ? 500 : 250);
	}
	line(27, text);
	
	snprintf(text, sizeof(text), "%u%% %u/%u",
	         unsigned(sender.size()
	                    ? sender.offset() * 100 / sender.size() : 0),
	         unsigned(sender.offset()), unsigned(sender.size()));
	line(36, text);
      uint64_t sec=transfer_clock.elapsed(transferNowMs())/1000;
      snprintf(text,sizeof(text),"%lum%02lus retry:%u",(unsigned long)(sec/60),(unsigned long)(sec%60),unsigned(sender.retries()));line(45,text);
      line(56,"Hold press: cancel");break;
    }
    case Screen::Result:{
      bool ok=sender.state()==Sender::State::Complete;
      uint32_t total=sender.size(),done=sender.offset()>total?total:sender.offset(),left=total-done;
      uint32_t pct=total?uint64_t(done)*1000/total:0;
      line(18,ok?"Transfer complete":"Transfer aborted");
      snprintf(text,sizeof(text),"Tx:%u/%u B",unsigned(done),unsigned(total));line(27,text);
      snprintf(text,sizeof(text),"Left:%u B  %u.%u%%",unsigned(left),unsigned(pct/10),unsigned(pct%10));line(36,text);
      uint64_t sec=transfer_clock.elapsed(transferNowMs())/1000;
      snprintf(text,sizeof(text),"%lum%02lus retry:%u",(unsigned long)(sec/60),(unsigned long)(sec%60),unsigned(sender.retries()));line(45,text);
      line(56,"Press: menu; CLI err");break;
    }
    case Screen::USB:
      line(18,"Copy target .bin files");line(27,"Eject on computer");line(36,"Keys are not on USB");
      line(45,storage.ioError()?"Storage I/O error":"2 MB firmware drive");line(56,"Unplug + hold: back");break;
    case Screen::Frequency:
      line(18,"Discovery MHz:");line(27,edit_frequency);snprintf(text,sizeof(text),"Digit %u/9",digit+1);line(36,text);
      line(45,"Up/Dn +/-; press next");line(56,notice[0]?notice:"Hold save; left back");break;
    case Screen::Format:
      line(18,"FORMAT QSPI DRIVE?");line(27,"Deletes all 2 MB");line(36,"Settings/keys kept");line(45,"Left: cancel");line(56,"Hold press 2s: erase");break;
  }
  display.endFrame();dirty=false;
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
  uint32_t id;do{if(!nRFCrypto.Random.generate(reinterpret_cast<uint8_t*>(&id),sizeof(id))){message("Random generator failed");return;}}while(!id);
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
  if(screen==Screen::Format){if(next!=Button::None){screen=Screen::Home;dirty=true;}else if(select==Button::Long){image.close();message("Formatting; please wait");paint();bool ok=storage.format();scanFiles();screen=Screen::Home;message(ok?"Formatted":"Format failed: QSPI I/O");}return;}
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
  if(next==Button::Short)home=(home+1)%7;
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
  }}
}
void begin(NodePrefs* p,void (*restoreUI)()) {
  prefs=p;restore_ui=restoreUI;
  nv_ready=nv.begin("lora-sender",false);
  fsk_enabled=nv_ready&&nv.getBool("fsk",false);
  if(nv_ready&&nv.getBytesLength("sessions")==sizeof(entries))nv.getBytes("sessions",entries,sizeof(entries));
  for(unsigned i=0;i<MAX_SESSIONS;++i)if(validEntry(entries[i]))entries[entry_count++]=entries[i];
  for(unsigned i=entry_count;i<MAX_SESSIONS;++i)entries[i]=Entry{};
  if(entry_count)frequency=entries[entry_count-1].session.frequency;
  const uint8_t pins[]={JOYSTICK_DOWN,JOYSTICK_PRESS,JOYSTICK_UP,JOYSTICK_LEFT,JOYSTICK_RIGHT,PIN_BACK_BTN};
  for(auto pin:pins)pinMode(pin,INPUT_PULLUP);
  next_button.update(digitalRead(JOYSTICK_DOWN)==LOW,millis());select_button.update(digitalRead(JOYSTICK_PRESS)==LOW,millis());
  up_button.update(digitalRead(JOYSTICK_UP)==LOW,millis());back_button.update(digitalRead(JOYSTICK_LEFT)==LOW,millis());
  menu_button.update(digitalRead(PIN_BACK_BTN)==LOW,millis());
  storage.begin();scanFiles();
#ifdef HSM_FILE_SOURCE
  compactBegin();
#endif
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
bool command(const char* text,char* reply,size_t cap) {
  if(strncmp(text,"ota ",4))return false;
#ifdef HSM_FILE_SOURCE
  if (imageAdmin(text,reply,cap)) return true;
  if (upload_active) { snprintf(reply,cap,"ERR upload active"); return true; }
#endif
  if(sharingCommand(text,reply,cap))return true;
  const char* result="Use ota sender [MHz], companion, status, targets, target N, freq MHz, cancel, forget all";
  if(!strcmp(text,"ota status")){
    snprintf(reply,cap,"mode=%s pending=%u sessions=%u freq=%.6f tx=%u/%u retries=%u storage=%s elapsed_ms=%llu",enabled?"sender":"companion",enter_pending,entry_count,frequency/1000000.0,unsigned(sender.offset()),unsigned(sender.size()),unsigned(sender.retries()),storage.local()?"ready":storage.exported()?"USB":storage.available()?"unformatted":"missing",static_cast<unsigned long long>(transfer_clock.elapsed(transferNowMs())));return true;
  }
  if(!strcmp(text,"ota error")){snprintf(reply,cap,"%s",sender.error()?sender.error():"No transfer error");return true;}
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
    result=persist()?"Saved OTA sessions removed":"RAM cleared; settings erase failed";
  }
  snprintf(reply,cap,"%s",result);return true;
}
void loop(bool quiet) {
  uint32_t now=millis();transferNowMs();
  auto next=next_button.update(digitalRead(JOYSTICK_DOWN)==LOW,now);
  auto select=select_button.update(digitalRead(JOYSTICK_PRESS)==LOW,now);
  auto up=up_button.update(digitalRead(JOYSTICK_UP)==LOW,now);
  auto back=back_button.update(digitalRead(JOYSTICK_LEFT)==LOW,now);
  auto right=right_button.update(digitalRead(JOYSTICK_RIGHT)==LOW,now);
  auto menu=menu_button.update(digitalRead(PIN_BACK_BTN)==LOW,now);
  if(!enabled){
#ifdef HSM_FILE_SOURCE
    if (upload_active) return;
#endif
    if(menu==Button::Long)requestEnter();
    if(enter_pending&&uint32_t(now-requested_at)>30000){enter_pending=false;message("Mesh TX busy; sender entry cancelled");}
    if(enter_pending&&quiet&&uint32_t(now-requested_at)>500){
      enter_pending=false;enabled=true;screen=Screen::Home;seen_count=0;dirty=true;
      display.turnOn();
      if(!transport.begin(frequency)){message("OTA radio init failed; return to companion");}
      else if(!notice[0])message("Companion paused; USB CLI available");
    }else return;
  }else{
    if(menu==Button::Short&&screen!=Screen::Sending&&screen!=Screen::USB){
      image.close();notice[0]=0;dirty=true;
      if(screen==Screen::Confirm)screen=Screen::Files;
      else if(screen!=Screen::Sending&&screen!=Screen::USB)screen=Screen::Home;
      // Do not reinterpret this event as selection or format confirmation.
    }else if(screen==Screen::Files){
      if(file_count){
        if(next==Button::Short||up==Button::Short){
          selected=(selected+file_count+(next==Button::Short?1:-1))%file_count;
          file_scroll=0;dirty=true;
        }
        if(back!=Button::None&&file_scroll){--file_scroll;dirty=true;}
        if(right!=Button::None&&file_scroll+1<strlen(files[selected])){++file_scroll;dirty=true;}
        if(select==Button::Short){notice[0]=0;chooseFile();dirty=true;}
      }
    }else{
    if(screen==Screen::Confirm&&file_count){
      if(back!=Button::None&&file_scroll){--file_scroll;dirty=true;}
      if(right!=Button::None&&file_scroll+1<strlen(files[selected])){++file_scroll;dirty=true;}
    }
    if(up==Button::Short){
      unsigned count=screen==Screen::Home?7:screen==Screen::Targets?seen_count:screen==Screen::Saved?entry_count:screen==Screen::Files?file_count:0;
      unsigned& row=screen==Screen::Home?home:selected;
      if(count){row=(row+count-1)%count;dirty=true;}
      else if(screen==Screen::Frequency){static const unsigned pos[]={0,1,2,4,5,6,7,8,9};
        char& c=edit_frequency[pos[digit]];c=c=='0'?'9':c-1;dirty=true;}
    }events(next,select);
    }
  }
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
    if(sender.active()&&!sender.waiting()&&(dirty||uint32_t(millis()-last_paint)>=1000))paint();
    if(sender.active()&&!sender.waiting())transport.sampleNoise();
    sender.tick(transport);
    if(!sender.active()){
      transfer_clock.stop(transferNowMs());
      image.close();screen=Screen::Result;message(sender.state()==Sender::State::Complete?"Transfer complete":sender.error());
    }else if(!sender.waiting()&&uint32_t(millis()-last_paint)>=1000)dirty=true;
  }else if(screen==Screen::Targets)discovery();
  // Refresh the idle noise estimate, without repainting on every sample.
  if(screen!=Screen::Sending&&screen!=Screen::Result&&uint32_t(millis()-last_paint)>=2000)dirty=true;
  if(dirty&&(!sender.active()||!sender.waiting()))paint();
}
}
#endif
