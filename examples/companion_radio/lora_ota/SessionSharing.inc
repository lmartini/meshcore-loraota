// Included inside companion_ota after persist() in either sender implementation.
static int share_channel=-1;
static Entry share_pending{};
static bool share_pending_valid=false;
static bool shareBusy(){return
#ifdef MESHCORE_NRF_CLI_OTA
 upload_active ||
#endif
 sender.active()||screen==Screen::Confirm||storage.exported()||enter_pending||leave_pending;}
static bool commitSessions(const Entry* next,unsigned count){
  if(!nv_ready||nv.putBytes("sessions",next,sizeof(entries))!=sizeof(entries))return false;
  memcpy(entries,next,sizeof(entries));entry_count=count;
  image.close();have_session=false;seen_count=0;memset(&session,0,sizeof(session));
  if(enabled)screen=Screen::Home;dirty=true;return true;
}
static const char* importSession(const Entry& e){
  if(shareBusy())return "Busy: cancel/back or eject USB first";
  Entry next[MAX_SESSIONS];memcpy(next,entries,sizeof(next));unsigned count=entry_count;
  if(!mergeSession(next,count,e))return "Session list full; remove old sessions first";
  return commitSessions(next,count)?"Session imported; use ota targets":"Session save failed; RAM unchanged";
}
void receivedSessionChannel(uint8_t channel,const char* text){
  if(share_channel<0||channel!=share_channel||share_pending_valid||shareBusy())return;
  // MeshCore group text normally includes the sending node's name and ': '.
  const char* token=text;
  if(strncmp(token,"LOTA1:",6)){const char* p=strstr(text,": LOTA1:");if(!p)return;token=p+2;}
  Entry e{};if(!decodeSession(token,e))return;
  share_pending=e;share_pending_valid=true;
  message("Session received: ota pending / ota accept");
}
#ifdef HSM_V4_OTA
#define OTA_SESSION_PATH "/spiffs/ota/ota-sessions.txt"
#else
#define OTA_SESSION_PATH "/ota/ota-sessions.txt"
#endif
static bool shareWrite(const char* data,size_t n){
#if defined(MESHCORE_NRF_CLI_OTA)
  return storage.writeSessions(data,n);
#elif defined(MESHCORE_WIO_L1_OTA)
  File32 f;if(!f.open(storage.volume(),"/ota-sessions.txt",O_WRONLY|O_CREAT|O_TRUNC))return false;
  bool ok=f.write(data,n)==n;ok=f.sync()&&ok;f.close();return ok;
#else
  FILE* f=fopen(OTA_SESSION_PATH,"wb");if(!f)return false;
  bool ok=fwrite(data,1,n,f)==n;ok=fflush(f)==0&&ok;ok=fclose(f)==0&&ok;return ok;
#endif
}
static bool shareRead(char* data,size_t cap,size_t& n){
#if defined(MESHCORE_NRF_CLI_OTA)
  bool ok=storage.readSessions(data,cap,n);
#elif defined(MESHCORE_WIO_L1_OTA)
  File32 f;if(!f.open(storage.volume(),"/ota-sessions.txt",O_RDONLY))return false;
  if(f.fileSize()>=cap){f.close();return false;}n=size_t(f.fileSize());bool ok=f.read(data,n)==int(n);f.close();
#else
  FILE* f=fopen(OTA_SESSION_PATH,"rb");if(!f)return false;
  n=fread(data,1,cap-1,f);bool ok=!ferror(f)&&fgetc(f)==EOF;fclose(f);
#endif
  data[n]=0;return ok;
}
static bool shareNumber(const char* text,unsigned& n){
  if(!*text)return false;n=0;while(*text){if(*text<'0'||*text>'9'||n>25)return false;n=n*10+unsigned(*text++-'0');}return n<=255;
}
#ifdef MESHCORE_NRF_CLI_OTA
// Do not inline the large session-file buffers into every OTA command's
// stack frame. In particular, upload verification and settings saves nest
// their own filesystem calls below the command dispatcher.
__attribute__((noinline))
#endif
static bool sharingCommand(const char* text,char* reply,size_t cap){
  const char* result=nullptr;
  if(!strncmp(text,"ota export ",11)){
    unsigned n;if(!shareNumber(text+11,n)||!n||n>entry_count)result="Use ota export N (see ota targets)";
    else if(!encodeSession(entries[n-1],reply,cap))result="Export failed: invalid session or small reply buffer";
    else return true;
  }else if(!strncmp(text,"ota import ",11)){
    Entry e{};result=decodeSession(text+11,e)?importSession(e):"Invalid LOTA1 token/checksum";
  }else if(!strncmp(text,"ota listen ",11)){
    unsigned n;
    if(!strcmp(text+11,"off")){share_channel=-1;share_pending_valid=false;memset(&share_pending,0,sizeof(share_pending));result="Session reception disabled";}
    else if(shareNumber(text+11,n)){share_channel=int(n);snprintf(reply,cap,"Listening on channel index %u until reboot; confirm with ota accept",n);return true;}
    else result="Use ota listen CHANNEL_INDEX|off";
  }else if(!strcmp(text,"ota pending")){
    if(!share_pending_valid)result="No pending session";
    else{snprintf(reply,cap,"%s %.6f MHz; ota accept or ota reject",share_pending.name,share_pending.session.frequency/1000000.0);return true;}
  }else if(!strcmp(text,"ota accept")){
    if(!share_pending_valid)result="No pending session";
    else{result=importSession(share_pending);if(!strcmp(result,"Session imported; use ota targets")){share_pending_valid=false;memset(&share_pending,0,sizeof(share_pending));}}
  }else if(!strcmp(text,"ota reject")){
    share_pending_valid=false;memset(&share_pending,0,sizeof(share_pending));result="Pending session cleared";
  }else if(!strcmp(text,"ota save")||!strcmp(text,"ota load")){
    if(shareBusy()||!storage.local())result="Cancel/back and safely eject USB; storage must be mounted locally";
    else if(!strcmp(text,"ota save")){
      char data[MAX_SESSIONS*119+1];size_t n=0;bool ok=entry_count!=0;
      for(unsigned i=0;i<entry_count&&ok;++i){ok=encodeSession(entries[i],data+n,sizeof(data)-n);if(ok){n+=118;data[n++]='\n';}}
      if(ok)ok=shareWrite(data,n);
      char check[sizeof(data)];size_t size=0;
      if(ok)ok=shareRead(check,sizeof(check),size)&&size==n&&!memcmp(check,data,n);
#ifdef MESHCORE_NRF_CLI_OTA
      result=ok?"Saved and verified /ota/ota-sessions.txt (contains keys)":"Session file export failed (or no saved sessions)";
#else
      result=ok?"Saved and verified /ota-sessions.txt (contains keys)":"Session file export failed (or no saved sessions)";
#endif
    }else{
      char data[MAX_SESSIONS*120+1];size_t n=0;
      Entry next[MAX_SESSIONS];memcpy(next,entries,sizeof(next));unsigned count=entry_count,lines=0;
      bool ok=shareRead(data,sizeof(data),n)&&n&&!memchr(data,0,n);
      char* p=data;
      while(ok&&*p){char* end=strchr(p,'\n');if(end)*end=0;size_t len=strlen(p);if(len&&p[len-1]=='\r')p[len-1]=0;
        Entry e{};ok=++lines<=MAX_SESSIONS&&decodeSession(p,e)&&mergeSession(next,count,e);
        if(!end)break;p=end+1;
      }
      result=ok&&lines?(commitSessions(next,count)?"Session file imported; use ota targets":"Session save failed; RAM unchanged"):
        "Invalid session file or list full; nothing imported";
    }
  }else return false;
  snprintf(reply,cap,"%s",result);return true;
}
