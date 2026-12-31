// SPDX-License-Identifier: MIT
// Included by the two small-display senders inside companion_ota.
using hsm::live::RouteSettings;
bool uploading() { return upload_active; }
#ifdef HSM_V4_OTA
static Button compactButton;
static char files[32][49];
static unsigned file_count=0,selected=0;
static void scanFiles() {
  selected=file_count=0;
  auto dir=SPIFFS.open("/");
  while (dir && file_count<32) {
    auto f=dir.openNextFile();
    if (!f) break;
    const char* path=f.path();
    while (path && *path=='/') ++path;
    if (!path || strncmp(path,"ota/",4)) { f.close(); continue; }
    const char* name=path+4;
    size_t n=strlen(name);
    if (!f.isDirectory() && n>=5 && n<sizeof(files[0]) && name[0]!='.' &&
        !strcasecmp(name+n-4,".bin")) strcpy(files[file_count++],name);
    f.close();
  }
  dir.close();
}
static bool saveRoute(const RouteSettings& s) {
  return nv_ready && nv.putBytes("hsm-route",&s,sizeof(s))==sizeof(s);
}
#else
// Keep credentials off the removable FAT volume. LittleFS rename commits a
// verified replacement atomically, leaving the previous file on write failure.
static bool loadRoute(const char* name,RouteSettings& s) {
  using namespace Adafruit_LittleFS_Namespace;
  Adafruit_LittleFS_Namespace::File f(ExtraFS);
  if (!f.open(name,FILE_O_READ)) return false;
  bool ok=f.size()==sizeof(s) && f.read(&s,sizeof(s))==int(sizeof(s));
  f.close(); return ok;
}
static bool saveRoute(const RouteSettings& s) {
  using namespace Adafruit_LittleFS_Namespace;
  const char* tmp="/hsm-new";
  ExtraFS.remove(tmp);
  Adafruit_LittleFS_Namespace::File f(ExtraFS);
  if (!f.open(tmp,FILE_O_WRITE)) return false;
  bool ok=f.write(reinterpret_cast<const uint8_t*>(&s),sizeof(s))==sizeof(s);
  f.close();
  auto check=new(std::nothrow) RouteSettings;
  if (!check) return false;
  ok=ok && loadRoute(tmp,*check) && !memcmp(&s,check,sizeof(s));
  ::clean(check,sizeof(s)); delete check;
  return ok && ExtraFS.rename(tmp,"/hsm-route");
}
#endif
static void compactBegin() {
  RouteSettings stored;
#ifdef HSM_V4_OTA
  if (nv_ready && nv.getBytesLength("hsm-route") &&
      nv.getBytes("hsm-route",&stored,sizeof(stored))!=sizeof(stored)) stored.format=0;
#else
  if (ExtraFS.exists("/hsm-route") && !loadRoute("/hsm-route",stored)) stored.format=0;
#endif
  hsmController.configure(saveRoute,stored);
  ::clean(&stored,sizeof(stored));
}
#include "CompactUpload.inc"
#include "CompactPanel.inc"
