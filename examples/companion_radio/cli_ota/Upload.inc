// Included inside companion_ota. Commands are bounded to fit one BLE frame.
static bool filename(const char* name){
  size_t n=strlen(name);if(n<5||n>48||strcasecmp(name+n-4,".bin"))return false;
  for(size_t i=0;i<n;++i)if(!((name[i]>='a'&&name[i]<='z')||(name[i]>='A'&&name[i]<='Z')||
    (name[i]>='0'&&name[i]<='9')||name[i]=='_'||name[i]=='-'||name[i]=='.'))return false;
  return name[0]!='.'&&!strstr(name,"..");
}
static int nibble(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;}
static bool unhex(const char* text,uint8_t* out,size_t n){
  if(strlen(text)!=n*2)return false;
  for(size_t i=0;i<n;++i){int a=nibble(text[2*i]),b=nibble(text[2*i+1]);if(a<0||b<0)return false;out[i]=uint8_t(a*16+b);}return true;
}
static void abortUpload(){upload_file.close();upload_active=false;QSPIFlash.remove("/ota/.upload");}
// Keep upload parsing/verification frames out of unrelated menu commands.
__attribute__((noinline)) static bool uploadCommand(const char* text,char* reply,size_t cap){
  if(strncmp(text,"ota put ",8))return false;
  const char* result="ERR use: ota put begin NAME SIZE SHA256 | data OFFSET HEX | end | abort | status";
  if(!strcmp(text,"ota put status")){
    snprintf(reply,cap,"upload=%u offset=%lu size=%lu name=%s",upload_active,(unsigned long)upload_offset,(unsigned long)upload_size,upload_name);return true;
  }
  if(sender.active()||screen==Screen::Confirm||enter_pending||leave_pending)result="ERR busy: cancel transfer first";
  else if(!storage.local())result="ERR QSPI filesystem unavailable";
  else if(!strcmp(text,"ota put abort")){abortUpload();result="OK upload discarded";}
  else if(!strncmp(text,"ota put begin ",14)){
    char name[49],sha[65],extra;unsigned long size;uint8_t hash[32];
    if(sscanf(text+14,"%48s %lu %64s %c",name,&size,sha,&extra)!=3||!filename(name)||
       size<8||size>MAX_IMAGE_SIZE||!unhex(sha,hash,32))result="ERR invalid filename/size/SHA256";
    else if(upload_active){
      if(upload_size==size&&!strcmp(upload_name,name)&&!memcmp(upload_sha,hash,32)){
        snprintf(reply,cap,"OK offset=%lu",(unsigned long)upload_offset);return true;
      }result="ERR different upload active; use ota put abort";
    }else {
      char path[80];snprintf(path,sizeof(path),"/ota/%s",name);
      uint32_t total=store.getStorageTotalKb(),used=store.getStorageUsedKb();
      if(QSPIFlash.exists(path))result="ERR file exists; remove explicitly or use another name";
      else if(total<=used+64||(size+1023)/1024>total-used-64)result="ERR insufficient space (64KB reserved for companion)";
      else {
        QSPIFlash.remove("/ota/.upload");
        if(!upload_file.open("/ota/.upload",FILE_O_WRITE))result="ERR cannot create upload";
        else {upload_active=true;upload_size=size;upload_offset=0;memcpy(upload_sha,hash,32);strcpy(upload_name,name);result="OK offset=0";}
      }
    }
  }else if(!strncmp(text,"ota put data ",13)){
    char hex[129],extra;unsigned long offset;uint8_t data[64];
    if(!upload_active)result="ERR no upload";
    else if(sscanf(text+13,"%lu %128s %c",&offset,hex,&extra)!=2||!strlen(hex)||(strlen(hex)&1)||!unhex(hex,data,strlen(hex)/2))result="ERR invalid offset/hex";
    else {
      size_t n=strlen(hex)/2;
      if(offset==upload_offset&&offset<=upload_size&&n<=upload_size-offset){
        if(upload_file.write(data,n)!=n){abortUpload();result="ERR flash write failed";}
        else {upload_offset+=n;snprintf(reply,cap,"OK offset=%lu",(unsigned long)upload_offset);return true;}
      }else if(offset<upload_offset&&n<=upload_offset-offset){
        // Duplicate chunks must match committed bytes after a lost reply.
        upload_file.close();auto check=QSPIFlash.open("/ota/.upload",FILE_O_READ);uint8_t old[64];
        bool same=check&&check.seek(offset)&&check.read(old,n)==int(n)&&!memcmp(old,data,n);check.close();
        bool reopened=upload_file.open("/ota/.upload",FILE_O_WRITE)&&upload_file.seek(upload_offset);
        if(!reopened){abortUpload();result="ERR cannot reopen upload";}
        else if(same){snprintf(reply,cap,"OK offset=%lu",(unsigned long)upload_offset);return true;}
        else result="ERR duplicate bytes differ";
      }else result="ERR offset/size mismatch";
    }
  }else if(!strcmp(text,"ota put end")){
    if(!upload_active||upload_offset!=upload_size)result="ERR incomplete upload";
    else {
      upload_file.close();FileImage check;ImageInfo checked{};const char* error=nullptr;
      bool ok=check.openPath("/ota/.upload")&&inspectImage(check,checked,error)&&!memcmp(checked.sha,upload_sha,32);check.close();
      if(!ok){abortUpload();result="ERR image validation/SHA256 failed";}
      else {char path[80];snprintf(path,sizeof(path),"/ota/%s",upload_name);
        if(!QSPIFlash.rename("/ota/.upload",path)){abortUpload();result="ERR publish failed";}
        else {upload_active=false;result="OK image verified and stored";}
      }
    }
  }
  snprintf(reply,cap,"%s",result);return true;
}
static void fileCommand(unsigned requested,char* reply,size_t cap){
  auto dir=QSPIFlash.open("/ota",FILE_O_READ);unsigned count=0;
  if(!dir){snprintf(reply,cap,"ERR storage unavailable");return;}
  while(true){auto f=dir.openNextFile(FILE_O_READ);if(!f)break;
    const char* name=f.name();const char* slash=strrchr(name,'/');if(slash)name=slash+1;
    if(!f.isDirectory()&&filename(name)){++count;if(requested==count){snprintf(reply,cap,"%u: %s %lu B",count,name,(unsigned long)f.size());f.close();dir.close();return;}}
    f.close();
  }dir.close();snprintf(reply,cap,requested?"ERR no such file; count=%u":"files=%u; ota file N; ota select NAME.bin",count);
}
