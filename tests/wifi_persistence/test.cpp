#include <cstdio>
#include <cstring>
#include <string>

#include "../../examples/companion_radio/NodePrefs.h"

class ReplayStream : public Stream {
  const char* _text;
  int _pos = 0;
  int _len;

public:
  explicit ReplayStream(const char* text) : _text(text), _len(strlen(text)) { }

  int available() override { return _len - _pos; }
  int read() override { return _pos < _len ? _text[_pos++] : -1; }
  int peek() override { return _pos < _len ? _text[_pos] : -1; }
};

class CaptureStream : public Stream {
  std::string _text;

  size_t emit(long long value) {
    char text[24];
    int length = snprintf(text, sizeof(text), "%lld", value);
    return write(reinterpret_cast<const uint8_t*>(text), length);
  }

public:
  size_t write(uint8_t value) override {
    _text.push_back(static_cast<char>(value));
    return 1;
  }

  size_t write(const uint8_t* buffer, size_t size) override {
    _text.append(reinterpret_cast<const char*>(buffer), size);
    return size;
  }

  size_t print(unsigned char value, int = DEC) override { return emit(value); }
  size_t print(int value, int = DEC) override { return emit(value); }
  size_t print(unsigned int value, int = DEC) override { return emit(value); }
  size_t print(long value, int = DEC) override { return emit(value); }
  size_t print(unsigned long value, int = DEC) override { return emit(value); }
  size_t print(long long value, int = DEC) override { return emit(value); }
  size_t print(unsigned long long value, int = DEC) override { return emit(value); }

  const std::string& text() const { return _text; }
};


#include <cassert>
bool CommonRadioPrefs::setByKey(const char*, const char*) {return false;}
bool CommonRadioPrefs::getByKey(const char*, char*, size_t) {return false;}

#include "../../examples/companion_radio/WifiPrefsPersistence.h"
#include "../../examples/companion_radio/ConnectionMode.h"

// RAM-backed File/Store simulate persistence faults; real NodePrefs and parser run.
struct MemoryFile : ReplayStream {
  bool opened;
  MemoryFile(const char* text, bool good) : ReplayStream(text), opened(good) {}
  explicit operator bool() const { return opened; }
  void close() {}
};
struct Store {
  enum Fault { NONE, SAVE_FAIL, OPEN_FAIL, TRUNCATED, STALE, WRONG_NAME,
               WRONG_SSID, WRONG_PASSWORD, WRONG_ENABLE, WRONG_MODE } fault = NONE;
  std::string bytes;
  bool savePrefs(NodePrefs& prefs) {
    if (fault == SAVE_FAIL) return false;
    if (fault == STALE) return true;
    // Do not copy NodePrefs: nested serializers contain parent pointers.
    CaptureStream current;
    assert(prefs.saveSerial(current));
    NodePrefs stored;
    ReplayStream replay(current.text().c_str());
    assert(stored.loadSerial(replay));
    if (fault == WRONG_NAME) strcpy(stored.node_name, "wrong");
#ifdef ENABLE_WIFI_INTERFACE
    if (fault == WRONG_SSID) strcpy(stored.wifi_ssid, "wrong");
    if (fault == WRONG_PASSWORD) strcpy(stored.wifi_pwd, "wrong");
    if (fault == WRONG_ENABLE) stored.wifi_enabled = !stored.wifi_enabled;
#endif
#ifdef MESHCORE_DUAL_TRANSPORT
    if (fault == WRONG_MODE) stored.connection_mode = !stored.connection_mode;
#endif
    CaptureStream output;
    assert(stored.saveSerial(output));
    bytes = output.text();
    if (fault == TRUNCATED) bytes.resize(bytes.size()/2);
    return true;
  }
  MemoryFile openRead(const char* path) {
    assert(!strcmp(path,"/prefs.json"));
    return MemoryFile(bytes.c_str(), fault != OPEN_FAIL);
  }
};
int main() {
  NodePrefs prefs;
  strcpy(prefs.node_name,"E290 OTA Companion");
#ifdef ENABLE_WIFI_INTERFACE
  strcpy(prefs.wifi_ssid,"Test WiFi");
  strcpy(prefs.wifi_pwd,"test\\pass\"word");
#endif
  Store store;
  for (unsigned en=0;en<2;++en) {
#ifdef ENABLE_WIFI_INTERFACE
    prefs.wifi_enabled=en;
#endif
#ifdef MESHCORE_DUAL_TRANSPORT
    prefs.connection_mode=en;
#endif
    assert(wifi_prefs::saveVerified(store,prefs));
    // Simulate restart with a fresh preference object.
    NodePrefs boot;
    auto file=store.openRead("/prefs.json");
    assert(boot.loadSerial(file));
    assert(wifi_prefs::matches(boot,prefs));
  }
  for (auto fault : {Store::SAVE_FAIL,Store::OPEN_FAIL,Store::TRUNCATED,
                     Store::WRONG_NAME
#ifdef ENABLE_WIFI_INTERFACE
                     ,Store::WRONG_SSID,Store::WRONG_PASSWORD,Store::WRONG_ENABLE
#endif
#ifdef MESHCORE_DUAL_TRANSPORT
                     ,Store::WRONG_MODE
#endif
                     }) {
    store.fault=fault;
    assert(!wifi_prefs::saveVerified(store,prefs));
  }
  store.fault=Store::NONE;
  assert(wifi_prefs::saveVerified(store,prefs));
  strcpy(prefs.node_name,"Changed name");
  store.fault=Store::STALE;
  assert(!wifi_prefs::saveVerified(store,prefs));
  store.fault=Store::NONE;
#ifdef ENABLE_WIFI_INTERFACE
  prefs.wifi_ssid[0]=prefs.wifi_pwd[0]=0;
#endif
  assert(wifi_prefs::saveVerified(store,prefs));
#ifdef MESHCORE_DUAL_TRANSPORT
  NodePrefs legacy;
  ReplayStream old("{name:legacy,wifi:{enabled:1,ssid:old-network}}");
  assert(legacy.loadSerial(old));
  assert(legacy.connection_mode == connection_mode::BLE);
  using namespace connection_mode;
  assert(effective(BLE, true, "net") == BLE);
  assert(effective(WIFI, true, "net") == WIFI);
  assert(effective(WIFI, false, "net") == BLE);
  assert(effective(WIFI, true, "") == BLE);
  assert(effective(255, true, "net") == BLE);
#endif
  puts("PASS: preferences round-trip, persistence failures, stale save rejection, and mode policy where enabled.");
}
