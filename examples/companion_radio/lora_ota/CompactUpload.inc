// SPDX-License-Identifier: MIT
// Wireless local CLI only. Never expose an incomplete image to either picker.
#ifdef HSM_V4_OTA
static fs::File incoming;
static constexpr size_t nameLimit=25; // /ota/ + name + NUL fits SPIFFS
static constexpr char scratchName[]="/ota/.incoming";
static String imagePath(const char* n) { return String("/ota/")+n; }
static bool existsImage(const char* n) { return SPIFFS.exists(imagePath(n)); }
static bool removeImage(const char* n) { return SPIFFS.remove(imagePath(n)); }
static bool startFile(unsigned n) {
  if (SPIFFS.totalBytes()<SPIFFS.usedBytes()+n+65536) return false;
  incoming=SPIFFS.open(scratchName,"w");
  return bool(incoming);
}
static bool publishImage(const char* name) { return SPIFFS.rename(scratchName,imagePath(name)); }
#else
static File32 incoming;
static constexpr size_t nameLimit=48;
static bool existsImage(const char* n) { return storage.volume()->exists(n); }
static bool removeImage(const char* n) { return storage.volume()->remove(n); }
static bool startFile(unsigned) {
  return incoming.open(storage.volume(),".incoming",O_CREAT|O_EXCL|O_WRONLY);
}
static bool publishImage(const char* name) { return storage.volume()->rename(".incoming",name); }
#endif
static uint32_t expectedSize,receivedBytes;
static char incomingName[49],expectedSHA[65];
static bool filename(const char* s) {
  size_t n=strlen(s);
  return n>=5 && n<=nameLimit && s[0]!='.' && !strstr(s,"..") &&
    strspn(s,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")==n &&
    !strcasecmp(s+n-4,".bin");
}
static void discardImage() {
  incoming.close(); removeImage(".incoming"); upload_active=false;
}
static bool inspectLocal(const char* name, char* sha, lora_sender::ImageInfo& meta) {
  FileImage check; const char* why=nullptr;
  bool ok=check.open(name) && inspectImage(check,meta,why);
  if (ok) hsm::live::hex(sha,meta.sha,32);
  check.close(); return ok;
}
static void fileCommand(unsigned n,char* out,size_t cap) {
  scanFiles();
  if (!n) snprintf(out,cap,"files=%u",file_count);
  else if (n<=file_count) snprintf(out,cap,"%u: %.96s",n,files[n-1]);
  else snprintf(out,cap,"ERR no such file");
}
static bool imageAdmin(const char* cmd,char* out,size_t cap) {
  if (strncmp(cmd,"ota ",4)) return false;
  const char* p=cmd+4;
  if (strncmp(p,"put ",4) && strncmp(p,"image ",6) && strncmp(p,"remove ",7) &&
      strcmp(p,"storage") && strcmp(p,"files") && strncmp(p,"file ",5)) return false;
  const char* result="ERR invalid image command";
  if ((enabled && strcmp(p,"storage")) || enter_pending || leave_pending) result="ERR return to companion mode";
  else if (!storage.local()) result="ERR storage unavailable";
  else if (!strcmp(p,"put status")) {
    snprintf(out,cap,"upload=%u offset=%lu size=%lu",upload_active,(unsigned long)receivedBytes,(unsigned long)expectedSize);
    return true;
  } else if (!strcmp(p,"storage")) {
    snprintf(out,cap,"local storage ready, max name %u characters",unsigned(nameLimit)); return true;
  } else if (!strcmp(p,"put abort")) {
    discardImage(); result="OK upload discarded";
  } else if (!strncmp(p,"put begin ",10)) {
    char name[49],sha[65],extra; unsigned long n; uint8_t digest[32];
    if (sscanf(p+10,"%48s %lu %64s %c",name,&n,sha,&extra)!=3 || !filename(name) ||
        n<8 || n>MAX_IMAGE_SIZE || !hsm::live::parseHex(sha,digest,32)) result="ERR name, size or SHA256";
    else if (upload_active) {
      if (n==expectedSize && !strcmp(name,incomingName) && !strcmp(sha,expectedSHA)) {
        snprintf(out,cap,"OK offset=%lu",(unsigned long)receivedBytes); return true;
      }
      result="ERR different upload active";
    } else if (existsImage(name)) result="ERR file exists";
    else {
      scanFiles();
      if (file_count>=32) result="ERR picker full";
      else {
        discardImage();
        if (!startFile(n)) result="ERR storage full or unavailable";
        else {
          strcpy(incomingName,name); strcpy(expectedSHA,sha);
          expectedSize=n; receivedBytes=0; upload_active=true; result="OK offset=0";
        }
      }
    }
  } else if (!strncmp(p,"put data ",9) && upload_active) {
    uint8_t bytes[64]; char hex[129],extra; unsigned long at;
    if (sscanf(p+9,"%lu %128s %c",&at,hex,&extra)!=2 ||
        !hsm::live::parseHex(hex,bytes,strlen(hex)/2)) result="ERR invalid chunk";
    else {
      unsigned n=strlen(hex)/2;
      if (at>receivedBytes || n>expectedSize-at || (at<receivedBytes && n>receivedBytes-at))
        result="ERR offset or length";
      else if (at==receivedBytes && incoming.write(bytes,n)!=n) {
        discardImage(); result="ERR storage write failed";
      } else {
        // A lost acknowledgement may repeat a chunk. Never append it twice.
        // The complete file must still match the declared SHA-256 below.
        if (at==receivedBytes) receivedBytes+=n;
        snprintf(out,cap,"OK offset=%lu",(unsigned long)receivedBytes); return true;
      }
    }
  } else if (!strcmp(p,"put end") && upload_active && receivedBytes==expectedSize) {
    incoming.close();
    ImageInfo meta{}; char sha[65];
    if (!inspectLocal(".incoming",sha,meta) || meta.size!=expectedSize || strcmp(sha,expectedSHA)) {
      discardImage(); result="ERR image validation or SHA256 failed";
    } else if (existsImage(incomingName) || !publishImage(incomingName)) {
      discardImage(); result="ERR cannot rename upload";
    } else { upload_active=false; scanFiles(); result="OK image verified and stored"; }
  } else if (upload_active) result="ERR finish upload or ota put abort";
  else if (!strcmp(p,"files")) { fileCommand(0,out,cap); return true; }
  else if (!strncmp(p,"file ",5)) {
    unsigned n;
    if (shareNumber(p+5,n) && n) { fileCommand(n,out,cap); return true; }
  } else if (!strncmp(p,"image ",6) && filename(p+6)) {
    char sha[65]; ImageInfo meta{};
    if (!inspectLocal(p+6,sha,meta)) result="ERR invalid/missing image";
    else {
      snprintf(out,cap,"size=%lu board=%lu sha256=%s",(unsigned long)meta.size,(unsigned long)meta.board,sha);
      return true;
    }
  } else if (!strncmp(p,"remove ",7) && filename(p+7)) {
    result=removeImage(p+7) ? "OK image removed" : "ERR removal failed";
  }
  snprintf(out,cap,"%s",result); return true;
}
