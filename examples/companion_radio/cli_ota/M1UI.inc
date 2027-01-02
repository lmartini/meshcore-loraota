// SPDX-License-Identifier: MIT
// Included only inside the opt-in CLI OTA sender on THINKNODE_M1.
// Page (TK, P1.10) / PIN_BUTTON1: next; hold (1s): back.
// Function (FK, P1.07) / PIN_BUTTON2: select;
// hold Function (2s): send/cancel/save. BLE and USB continue to use the same commands.
enum class M1Page { Home, Nearby, Saved, Files, FileName, Frequency, Storage };
static M1Page m1_page=M1Page::Home, m1_drawn_page=M1Page::Home;
static Screen m1_last_screen=Screen::Home, m1_drawn_screen=Screen::Home;
static unsigned m1_selected=0, m1_drawn_selected=0;
static bool m1_visible=false;
static char m1_drawn_file[49]="";
static unsigned m1_drawn_target=0;
static Button m1_select_button;
static char m1_files[32][49]{};
static unsigned m1_file_count=0, m1_file_index=0;
static char m1_frequency[16]="912.000000";
static unsigned m1_digit=0;
static constexpr unsigned M1_ROWS=5;

static void m1Changed(){dirty=true;m1_redraw=true;m1_visible=false;}
static void m1Page(M1Page page){m1_page=page;m1_selected=0;notice[0]=0;m1Changed();}
static bool m1Displayed(){return m1_visible&&m1_drawn_screen==screen&&
  m1_drawn_page==m1_page&&m1_drawn_selected==m1_selected&&
  (screen!=Screen::Confirm||(m1_drawn_target==chosen&&!strcmp(m1_drawn_file,selected_file)));}
static bool m1Run(const char* text){
  char reply[128];command(text,reply,sizeof(reply));message(reply);m1Changed();
  return !strncmp(reply,"OK",2)||!strncmp(reply,"Ready:",6);
}
static void m1ScanFiles(){
  m1_file_count=0;
  if(!storage.local()){message("QSPI unavailable");return;}
  auto dir=QSPIFlash.open("/ota",FILE_O_READ);
  if(!dir){message("Cannot open /ota");return;}
  bool overflow=false;
  while(true){
    auto f=dir.openNextFile(FILE_O_READ);if(!f)break;
    const char* name=f.name();const char* slash=strrchr(name,'/');if(slash)name=slash+1;
    if(!f.isDirectory()&&filename(name)){
      if(m1_file_count<32)snprintf(m1_files[m1_file_count++],49,"%s",name);
      else overflow=true;
    }
    f.close();
  }
  dir.close();
  // Copy names while the File is open; File::name() storage is not persistent.
  qsort(m1_files,m1_file_count,sizeof(m1_files[0]),[](const void* a,const void* b){
    return strcmp(static_cast<const char*>(a),static_cast<const char*>(b));
  });
  if(overflow)message("First 32 files; rest via CLI");
  else if(!m1_file_count)message("Upload .bin via BLE/USB");
}
static void m1Files(){m1Page(M1Page::Files);m1ScanFiles();}
static void m1Enter(){
  m1Page(M1Page::Home);m1_visible=false;m1_last_screen=screen;
  m1_select_button=Button{};
  pinMode(PIN_BUTTON2,INPUT_PULLUP);
  // Ignore a button already held when entering from the normal UI or CLI.
  m1_select_button.update(digitalRead(PIN_BUTTON2)==LOW,millis());
}
static void m1Poll(){
  // Keep the same USER button state machine serviced while UITask is paused.
  // Otherwise its old press/release could be replayed on return to companion.
  const int next=user_btn.check();
  const Button::Event select=m1_select_button.update(digitalRead(PIN_BUTTON2)==LOW,millis());
  if(screen!=m1_last_screen){m1_last_screen=screen;m1_visible=false;m1Changed();}
  if(transitioning())return;
  const bool back=next==BUTTON_EVENT_LONG_PRESS;
  const bool forward=next==BUTTON_EVENT_CLICK;
  const bool previous=next==BUTTON_EVENT_DOUBLE_CLICK;
  if(screen==Screen::Sending){
    if(select==Button::Long)m1Run("ota cancel");
    return;
  }
  if(screen==Screen::Confirm){
    if(back||forward||previous){m1Run("ota cancel");m1Files();}
    // Do not send before this exact confirmation has actually been displayed.
    else if(select==Button::Long&&m1Displayed())m1Run("ota send");
    return;
  }
  if(screen==Screen::Result){
    if(back||forward||previous||select==Button::Short){
      // Transfers may finish in GFSK; restart robust LoRa beacon discovery.
      if(m1Run("ota sender"))m1Page(M1Page::Home);
    }
    return;
  }
  if(upload_active){
    if(back||forward||previous||select!=Button::None){message("File upload active; use CLI");m1Changed();}
    return;
  }
  if(back){
    if(m1_page==M1Page::FileName){m1_page=M1Page::Files;m1_selected=m1_file_index;m1Changed();}
    else m1Page(M1Page::Home);
    return;
  }
  if(m1_page==M1Page::Frequency){
    static const uint8_t digits[]={0,1,2,4,5,6,7,8,9};
    if(forward||previous){char& c=m1_frequency[digits[m1_digit]];c=forward?(c=='9'?'0':c+1):(c=='0'?'9':c-1);m1Changed();}
    if(select==Button::Short){m1_digit=(m1_digit+1)%9;m1Changed();}
    if(select==Button::Long){char cmd[32];snprintf(cmd,sizeof(cmd),"ota freq %s",m1_frequency);if(m1Run(cmd))m1Page(M1Page::Home);}
    return;
  }
  if(m1_page==M1Page::FileName){
    if(forward||previous){m1_page=M1Page::Files;m1_selected=m1_file_index;m1Changed();}
    else if(select==Button::Short&&m1Displayed()){
      char cmd[64];snprintf(cmd,sizeof(cmd),"ota select %s",m1_files[m1_file_index]);m1Run(cmd);
    }
    return;
  }
  if(m1_page==M1Page::Storage){
    if(forward||previous||select==Button::Short)m1Page(M1Page::Home);
    return;
  }
  const unsigned count=m1_page==M1Page::Home?7:m1_page==M1Page::Nearby?seen_count:
    m1_page==M1Page::Saved?entry_count:m1_file_count;
  if(count&&m1_selected>=count){m1_selected=0;m1Changed();}
  if((forward||previous)&&count){m1_selected=(m1_selected+(previous?count-1:1))%count;m1Changed();return;}
  if(select!=Button::Short||!count||!m1Displayed())return;
  if(m1_page==M1Page::Home){
    switch(m1_selected){
      case 0:m1Page(M1Page::Nearby);break;
      case 2:m1Page(M1Page::Saved);break;
      case 3:m1Files();break;
      case 5:
        m1Page(M1Page::Frequency);m1_digit=0;
        snprintf(m1_frequency,sizeof(m1_frequency),"%lu.%06lu",(unsigned long)(frequency/1000000),(unsigned long)(frequency%1000000));break;
      case 4:m1Run(fsk_enabled?"ota fsk off":"ota fsk on");break;
      case 6:m1Page(M1Page::Storage);break;
      case 1:m1Run("ota companion");break;
    }
  }else if(m1_page==M1Page::Files){
    m1_file_index=m1_selected;m1Page(M1Page::FileName);
  }else{
    const int entry=m1_page==M1Page::Nearby?seen[m1_selected].entry:int(m1_selected);
    if(entry<0){message("No key: arm via companion");m1Changed();return;}
    char cmd[32];snprintf(cmd,sizeof(cmd),"ota target %u",unsigned(entry)+1);
    if(m1Run(cmd))m1Files();
  }
}

// The M1 driver maps 128 logical pixels to 200 physical pixels, with a
// 10-logical-pixel baseline offset. Nine rows at y=0..112 keep descenders on-panel.
static void m1Line(unsigned row,const char* text){
  if(row>8)return;
  char clipped[128];snprintf(clipped,sizeof(clipped),"%s",text);
  for(char* p=clipped;*p;++p)if(static_cast<unsigned char>(*p)<32||static_cast<unsigned char>(*p)>126)*p='?';
  const int width=display.width()-4;
  size_t n=strlen(clipped);
  if(display.getTextWidth(clipped)>width){
    while(n){clipped[--n]=0;char test[132];snprintf(test,sizeof(test),"%s...",clipped);
      if(display.getTextWidth(test)<=width){strcat(clipped,"...");break;}}
  }
  display.drawTextLeftAlign(2,int(row)*14,clipped);
}
static void m1Name(unsigned row,unsigned rows,const char* text){
  // Explicit pixel-width wrapping for all 48 allowed filename characters.
  while(*text&&rows--){
    char part[50];unsigned n=0;
    while(text[n]&&n<48){part[n]=text[n];part[n+1]=0;
      if(display.getTextWidth(part)>display.width()-4){part[n]=0;break;}++n;}
    if(!n)break;
    m1Line(row++,part);text+=n;
  }
}
static void m1Paint(){
  display.turnOn();display.startFrame();display.setTextSize(1);display.setColor(UIColor::primary_txt);
  char text[128],rate[24],rssi[12]="--",noise[12]="--";
  if(transport.hasRSSI())snprintf(rssi,sizeof(rssi),"%ld",lroundf(transport.lastRSSI()));
  if(transport.hasNoise())snprintf(noise,sizeof(noise),"%ld",lroundf(transport.noiseFloor()));
  if(screen!=Screen::Confirm&&!(screen==Screen::Home&&m1_page==M1Page::FileName)){
    snprintf(text,sizeof(text),"OTA %.3f MHz",frequency/1000000.0);
    m1Line(0,screen==Screen::Result?(sender.state()==Sender::State::Complete?"Transfer complete":"Transfer aborted"):text);
    snprintf(text,sizeof(text),"R:%s N~:%s dBm",rssi,noise);m1Line(1,text);
  }
  if(screen==Screen::Sending||screen==Screen::Result){
    speed(rate,sizeof(rate));m1Line(2,rate);
    const uint32_t total=sender.size(),done=sender.offset()>total?total:sender.offset();
    snprintf(text,sizeof(text),"Sent %lu B  %lu%%",(unsigned long)done,(unsigned long)(total?uint64_t(done)*100/total:0));m1Line(3,text);
    snprintf(text,sizeof(text),"Left %lu B",(unsigned long)(total-done));m1Line(4,text);
    const uint32_t sec=transfer_clock.elapsed(transferNowMs())/1000;
    snprintf(text,sizeof(text),"%lu:%02lu retry:%lu",(unsigned long)(sec/60),(unsigned long)(sec%60),(unsigned long)sender.retries());m1Line(5,text);
    m1Line(6,selected_file);
    m1Line(7,quietReturn.active()?"Auto exit: 30s quiet":screen==Screen::Result?"Session retained":sender.recovering()?"Recovering link":sender.probingFSK()?"Probing GFSK":"Sending firmware");
    m1Line(8,screen==Screen::Result?"Page/Fn: menu":"Hold Fn 2s: cancel");
  }else if(screen==Screen::Confirm){
    m1Line(0,"Overwrite target?");m1Line(1,entries[chosen].name);
    m1Name(2,5,selected_file);
    snprintf(text,sizeof(text),"Board %lu / %lu B",(unsigned long)info.board,(unsigned long)info.size);m1Line(7,text);
    m1Line(8,"Page:back Hold Fn:send");
  }else if(m1_page==M1Page::FileName){
    m1Line(0,"Firmware filename");m1Line(1,have_session?entries[chosen].name:"Select a target first");
    m1Name(2,5,m1_files[m1_file_index]);m1Line(7,notice);m1Line(8,"Page:back Fn:choose");
  }else if(m1_page==M1Page::Frequency){
    m1Line(2,"Discovery frequency");m1Line(3,m1_frequency);
    snprintf(text,sizeof(text),"Digit %u/9 (skip decimal)",m1_digit+1);m1Line(4,text);
    m1Line(5,"Page:+1 / double:-1");m1Line(6,"Fn:next / hold:save");m1Line(7,notice);m1Line(8,"Hold Page: back");
  }else if(m1_page==M1Page::Storage){
    m1Line(2,storage.local()?"QSPI filesystem ready":"QSPI unavailable");
    if(storage.local()){
      snprintf(text,sizeof(text),"Used: %lu KB",(unsigned long)store.getStorageUsedKb());m1Line(3,text);
      snprintf(text,sizeof(text),"Total: %lu KB",(unsigned long)store.getStorageTotalKb());m1Line(4,text);
    }
    m1Line(5,"Images in /ota");m1Line(6,"Upload via BLE / USB CLI");m1Line(8,"Page/Fn: back");
  }else{
    const unsigned count=m1_page==M1Page::Home?7:m1_page==M1Page::Nearby?seen_count:
      m1_page==M1Page::Saved?entry_count:m1_file_count;
    if(count&&m1_selected>=count)m1_selected=0;
    if(!count){m1Line(2,m1_page==M1Page::Nearby?"Listening for beacons":m1_page==M1Page::Saved?"No saved sessions":"No .bin files");}
    for(unsigned i=(m1_selected/M1_ROWS)*M1_ROWS;i<count&&i<(m1_selected/M1_ROWS+1)*M1_ROWS;++i){
      const char mark=i==m1_selected?'>':' ';
      if(m1_page==M1Page::Home){
        static const char* const names[]={"Find receivers","Return to companion","Saved sessions","Firmware files","GFSK","Frequency","Storage"};
        snprintf(text,sizeof(text),"%c %s%s",mark,names[i],i==4?(fsk_enabled?": ON":": OFF"):"");
      }else if(m1_page==M1Page::Files)snprintf(text,sizeof(text),"%c %u %s",mark,i+1,m1_files[i]);
      else if(m1_page==M1Page::Saved)snprintf(text,sizeof(text),"%c %u %s",mark,i+1,entries[i].name);
      else{
        const auto& s=seen[i];
        // Put RSSI before the ID so long identity text cannot hide signal level.
        snprintf(text,sizeof(text),"%c %lddBm %02x%02x %s",mark,lroundf(s.rssi),s.id[0],s.id[1],s.entry<0?"no key":"key OK");
      }
      m1Line(2+i%M1_ROWS,text);
    }
    m1Line(7,notice);m1Line(8,"Page:next Fn:select");
  }
  display.endFrame();last_paint=millis();dirty=false;m1_redraw=false;
  m1_drawn_screen=screen;m1_drawn_page=m1_page;m1_drawn_selected=m1_selected;
  m1_drawn_target=chosen;snprintf(m1_drawn_file,sizeof(m1_drawn_file),"%s",selected_file);m1_visible=true;
}
