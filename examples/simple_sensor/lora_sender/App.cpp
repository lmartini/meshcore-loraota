#ifdef MESHCORE_LORA_OTA_SENDER
// SPDX-License-Identifier: MIT
#include "App.h"
#include "Protocol.h"
#include "Storage.h"
#include "Buttons.h"
#include "RawRadio.h"
#include <helpers/ui/E290Display.h>
#include <esp_system.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <strings.h>

namespace lora_sender {
class FileImage:public ImageReader {
  FILE* file_=nullptr; uint32_t size_=0;
public:
  bool open(const char* name) {
    close(); char path[128]; snprintf(path,sizeof(path),"/ota/%s",name);
    file_=fopen(path,"rb"); if(!file_) return false;
    if(fseek(file_,0,SEEK_END)) { close(); return false; }
    long length=ftell(file_);
    if(length<0||length>long(APP_END-APP_START)) { close(); return false; }
    size_=uint32_t(length); return true;
  }
  void close() { if(file_) fclose(file_); file_=nullptr; size_=0; }
  uint32_t size() const override { return size_; }
  bool read(uint32_t offset,uint8_t* buffer,size_t n) override {
    return file_&&offset<=size_&&n<=size_-offset&&fseek(file_,offset,SEEK_SET)==0&&fread(buffer,1,n,file_)==n;
  }
};
static E290Display display;
static RawRadio radio;
static Sender sender;
static FileImage image;
static ImageInfo info{};
static Session session{};
static bool have_session=false;
static Button next_button,select_button;
enum class Screen { Home, Files, Confirm, Sending, Result, USB, SessionInfo, Format };
static Screen screen=Screen::Home;
static char files[32][96];
static unsigned file_count=0,selected=0,home_item=0;
static bool list_full=false,dirty=true;
static uint32_t last_paint=0,send_started=0;
static char notice[64]="",command[128]{};
static size_t command_length=0;
static bool command_overflow=false;
static const char* home_items[]={"Send firmware","USB file transfer","Session info","Format storage"};
static void message(const char* text) { snprintf(notice,sizeof(notice),"%s",text); dirty=true; }
static bool loadSessionPath(const char* path) {
  FILE* f=fopen(path,"rb"); if(!f) return false;
  char text[128]; size_t n=fread(text,1,sizeof(text)-1,f);
  bool too_long=fgetc(f)!=EOF; fclose(f); text[n]=0;
  return !too_long&&strlen(text)==n&&parseSession(text,session);
}
static void loadSession() {
  have_session=false;
  if(!storage.local()) return;
  struct stat s{};
  // Use the backup only for an interrupted rename, never hide an invalid new key.
  have_session=loadSessionPath(stat("/ota/SESSION.TXT",&s)==0?"/ota/SESSION.TXT":"/ota/SESSION.BAK");
}
static void scanFiles() {
  file_count=selected=0; list_full=false;
  if(!storage.local()) return;
  DIR* dir=opendir("/ota"); if(!dir) return;
  for(dirent* entry=readdir(dir);entry;entry=readdir(dir)) {
    size_t n=strlen(entry->d_name);
    if(n<5||n>=sizeof(files[0])||entry->d_name[0]=='.'||strcasecmp(entry->d_name+n-4,".bin")) continue;
    char path[128]; snprintf(path,sizeof(path),"/ota/%s",entry->d_name);
    struct stat s{}; if(stat(path,&s)||!S_ISREG(s.st_mode)) continue;
    if(file_count==32) { list_full=true; continue; }
    strcpy(files[file_count++],entry->d_name);
  }
  closedir(dir);
  qsort(files,file_count,sizeof(files[0]),[](const void* a,const void* b){ return strcasecmp(static_cast<const char*>(a),static_cast<const char*>(b)); });
}
static void line(int y,const char* text) { display.drawTextEllipsized(2,y,292,text); }
static void paint() {
  display.startFrame(); display.setTextSize(1); display.setColor(UIColor::primary_txt);
  line(0,"E290  DIRECT LORA OTA"); char text[100];
  switch(screen) {
    case Screen::Home:
      for(unsigned i=0;i<4;++i) { snprintf(text,sizeof(text),"%c %s",i==home_item?'>':' ',home_items[i]); line(20+16*i,text); }
      if(notice[0]) line(90,notice);
      else if(!storage.available()) line(90,"Storage/flash size error");
      else if(!storage.local()) line(90,"Storage needs format/check");
      else { snprintf(text,sizeof(text),"%u files | %u KiB volume",file_count,unsigned(storage.size()/1024)); line(90,text); }
      line(112,"BOOT: next   USER: select"); break;
    case Screen::Files: {
      if(!file_count) { line(25,"No .bin files. Copy via USB."); line(112,"Either button: back"); break; }
      unsigned first=(selected/4)*4;
      for(unsigned i=first;i<file_count&&i<first+4;++i) { snprintf(text,sizeof(text),"%c %s",i==selected?'>':' ',files[i]); line(20+18*(i-first),text); }
      snprintf(text,sizeof(text),"%u/%u%s",selected+1,file_count,list_full?" (list limited to 32)":""); line(96,text);
      line(112,"BOOT: next/hold back USER: select"); break;
    }
    case Screen::Confirm:
      line(20,files[selected]); snprintf(text,sizeof(text),"Board %u  %u bytes",unsigned(info.board),unsigned(info.size)); line(38,text);
      snprintf(text,sizeof(text),"%.6f MHz  SF5/BW500",session.frequency/1000000.0); line(56,text);
      snprintf(text,sizeof(text),"Session key ends %02x%02x",session.key[14],session.key[15]); line(74,text);
      line(92,"Overwrites target; no rollback"); line(112,"Hold USER 2s: SEND   BOOT: back"); break;
    case Screen::Sending:
      line(20,files[selected]);
      snprintf(text,sizeof(text),"%u%%  %u / %u bytes",unsigned(sender.offset()*100/sender.size()),unsigned(sender.offset()),unsigned(sender.size())); line(40,text);
      snprintf(text,sizeof(text),"Retries %u  Time %us",unsigned(sender.retries()),unsigned((millis()-send_started)/1000)); line(60,text);
      line(80,sender.state()==Sender::State::Begin?"Connecting...":sender.state()==Sender::State::End?"Verifying image...":"Sending firmware...");
      line(112,"Hold USER 2s: cancel"); break;
    case Screen::Result:
      line(22,notice);
      if(sender.state()==Sender::State::Complete) { line(48,"Receiver verified the image."); line(68,"Reboot pending. Check target health."); }
      else if(sender.dataSent()) { line(48,"Target may be incomplete."); line(68,"Retry from start or recover by USB."); }
      line(112,"Either button: menu"); break;
    case Screen::USB:
      line(24,"USB DRIVE MODE"); line(44,"Copy .bin files and SESSION.TXT");
      line(64,"Safely EJECT the drive on computer.");
      line(84,storage.ioError()?"Storage I/O error: recopy/check disk":"Menu returns after host eject.");
      line(112,"Unplugged? Hold USER to return."); break;
    case Screen::SessionInfo:
      if(have_session) {
        snprintf(text,sizeof(text),"Frequency %.6f MHz",session.frequency/1000000.0); line(24,text);
        snprintf(text,sizeof(text),"Key ends %02x%02x (saved)",session.key[14],session.key[15]); line(44,text);
      } else line(24,"No valid session loaded.");
      line(66,"Set SESSION.TXT via USB, or CDC:"); line(84,"session <MHz> <32 hex key digits>");
      line(112,"Either button: menu"); break;
    case Screen::Format:
      line(24,"FORMAT FIRMWARE STORAGE?"); line(46,"Deletes stored files and session.");
      line(68,"Sender firmware is retained."); line(112,"Hold USER 2s: format BOOT: cancel"); break;
  }
  display.endFrame(); dirty=false; last_paint=millis();
}
static void enterUSB() {
  image.close();
  if(storage.exportUSB()) { screen=Screen::USB; message(""); }
  else message("Cannot export: format/check storage");
}
static void chooseFile() {
  if(!have_session) { screen=Screen::SessionInfo; dirty=true; return; }
  if(!file_count||!image.open(files[selected])) { message("Cannot open image / wrong size"); screen=Screen::Home; return; }
  display.startFrame(); display.setTextSize(1); line(28,"Checking image and SHA-256..."); display.endFrame();
  const char* error;
  if(!inspectImage(image,info,error)) { image.close(); message(error); screen=Screen::Home; return; }
  screen=Screen::Confirm; dirty=true;
}
static void startSend() {
  if(!radio.begin(session.frequency)) { image.close(); message("SX1262 init failed; check radio"); screen=Screen::Home; return; }
  uint32_t id; do { id=esp_random(); } while(!id);
  if(!sender.begin(image,info,session,id)) { image.close(); message("Invalid transfer request"); screen=Screen::Home; return; }
  send_started=millis(); screen=Screen::Sending; dirty=true;
}
static void events(Button::Event next,Button::Event select) {
  if(screen==Screen::USB) {
    if(select==Button::Long) storage.reclaimDisconnected();
    return; // a connected host must eject before transferring ownership
  }
  if(screen==Screen::Sending) { if(select==Button::Long) sender.cancel(); return; }
  if(screen==Screen::Confirm) {
    if(next!=Button::None) { image.close(); screen=Screen::Files; dirty=true; }
    else if(select==Button::Long) startSend();
    return;
  }
  if(screen==Screen::Format) {
    if(next!=Button::None) { screen=Screen::Home; dirty=true; }
    else if(select==Button::Long) {
      display.startFrame(); display.setTextSize(1); line(28,"Formatting storage..."); display.endFrame();
      bool ok=storage.format(); loadSession(); scanFiles(); screen=Screen::Home;
      message(ok?"Formatted. Open USB file transfer.":"Format failed / flash size mismatch");
    }
    return;
  }
  if(next==Button::None&&select==Button::None) return;
  dirty=true;
  if(screen==Screen::Result||screen==Screen::SessionInfo) { screen=Screen::Home; notice[0]=0; return; }
  if(screen==Screen::Files) {
    if(!file_count||next==Button::Long) screen=Screen::Home;
    else if(next==Button::Short) selected=(selected+1)%file_count;
    else if(select==Button::Short) chooseFile();
    return;
  }
  if(next==Button::Short) { home_item=(home_item+1)%4; notice[0]=0; }
  if(select==Button::Short) switch(home_item) {
    case 0: scanFiles(); screen=Screen::Files; break;
    case 1: enterUSB(); break;
    case 2: loadSession(); screen=Screen::SessionInfo; break;
    case 3: image.close(); screen=Screen::Format; break;
  }
}
static bool saveSession(const char* text) {
  FILE* f=fopen("/ota/SESSION.NEW","w"); if(!f) return false;
  bool ok=fprintf(f,"%s\n",text)>0&&fflush(f)==0&&fsync(fileno(f))==0;
  if(fclose(f)) ok=false;
  if(!ok) { unlink("/ota/SESSION.NEW"); return false; }
  unlink("/ota/SESSION.BAK"); rename("/ota/SESSION.TXT","/ota/SESSION.BAK");
  if(rename("/ota/SESSION.NEW","/ota/SESSION.TXT")) {
    rename("/ota/SESSION.BAK","/ota/SESSION.TXT"); return false;
  }
  unlink("/ota/SESSION.BAK"); return true;
}
static void serialCommand() {
  if(!strcmp(command,"status")) {
    Serial.printf("state=%u offset=%lu size=%lu retries=%lu usb=%u\n",unsigned(sender.state()),
      (unsigned long)sender.offset(),(unsigned long)sender.size(),(unsigned long)sender.retries(),storage.exported());
  } else if(!strcmp(command,"cancel")) { sender.cancel(); Serial.println("Cancel requested"); }
  else if(sender.active()||screen==Screen::Confirm||!storage.local()) Serial.println("Busy: return to local menu first");
  else if(!strcmp(command,"usb")) { enterUSB(); Serial.println("Eject the drive on the host to finish"); }
  else {
    Session candidate{};
    if(!parseSession(command,candidate)) Serial.println("Use: session <MHz> <32 hex key digits>, status, cancel, usb");
    else if(!saveSession(command)) Serial.println("Session save failed");
    else { session=candidate; have_session=true; message("Session saved"); Serial.println("Session saved"); }
  }
}
void setup() {
  Serial.begin(115200);
  pinMode(LORA_SENDER_NEXT_PIN,INPUT_PULLUP); pinMode(LORA_SENDER_SELECT_PIN,INPUT_PULLUP);
  next_button.update(digitalRead(LORA_SENDER_NEXT_PIN)==LOW,millis());
  select_button.update(digitalRead(LORA_SENDER_SELECT_PIN)==LOW,millis());
  display.begin(); storage.begin(); loadSession(); scanFiles(); paint();
  Serial.println("E290 LoRa OTA sender. BOOT: next/back; USER: select/hold confirm.");
}
void loop() {
  uint32_t now=millis();
  events(next_button.update(digitalRead(LORA_SENDER_NEXT_PIN)==LOW,now),select_button.update(digitalRead(LORA_SENDER_SELECT_PIN)==LOW,now));
  // No key echo. Bound serial processing while waiting for radio ACKs.
  for(unsigned i=0;i<32&&Serial.available();++i) {
    char c=char(Serial.read());
    if(c=='\n'||c=='\r') {
      if(command_overflow) Serial.println("Command too long");
      else if(command_length) { command[command_length]=0; serialCommand(); }
      memset(command,0,sizeof(command)); command_length=0; command_overflow=false;
    } else if(command_length<sizeof(command)-1) command[command_length++]=c;
    else command_overflow=true;
  }
  if(storage.pollEject()) {
    loadSession(); scanFiles(); screen=Screen::Home;
    message(!storage.local()?"Mount failed; check/format disk":storage.ioError()?"USB I/O error: check/recopy files":"USB ejected; files reloaded");
  }
  static bool last_usb_error=false;
  if(screen==Screen::USB&&last_usb_error!=storage.ioError()) { last_usb_error=storage.ioError(); dirty=true; }
  if(screen==Screen::Sending) {
    sender.tick(radio);
    if(!sender.active()) {
      radio.stop(); image.close(); screen=Screen::Result;
      message(sender.state()==Sender::State::Complete?"IMAGE ACCEPTED; REBOOT PENDING":sender.error());
      Serial.println(notice);
    } else if(!sender.waiting()&&uint32_t(millis()-last_paint)>=1000) dirty=true;
  }
  // Refresh e-paper only after ACK receipt or between retry attempts.
  if(dirty&&(!sender.active()||!sender.waiting())) paint();
  delay(1);
}
}

#endif // MESHCORE_LORA_OTA_SENDER
