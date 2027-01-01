// Runs the ACTUAL ESP32 controller against fake SDK flash/NVS/radio APIs.
// This is a host test, not an ESP32 SDK build or hardware validation.
#include "stubs/FakeSDK.h"
#include <cassert>
uint32_t fake_clock=0;
SerialMock Serial;ESPMock ESP;WiFiMock WiFi;BoardMock board;SX1262 radio;
std::map<std::string,std::vector<uint8_t>> fake_nv;
bool nv_writes_ok=true;
#ifdef E290_REPEATER
namespace e290_battery { void poll() {} }
#endif
#if defined(E290_REPEATER) || defined(TEST_16MB)
esp_partition_t app0{0x10000,0x640000},app1{0x650000,0x640000},otadata{0xe000,0x2000};
#else
esp_partition_t app0{0x10000,0x330000},app1{0x340000,0x330000},otadata{0xe000,0x2000};
#endif
const esp_partition_t* running=&app0;
const esp_partition_t* selected=&app0;
std::vector<uint8_t> flash;size_t cursor=0;unsigned ota_begins=0;
#include "../../src/helpers/esp32/LoraOTA.cpp"
using namespace esp32_lora_ota;
void reset() {
  fake_clock=0;fake_nv.clear();nv_ready=false;nv_writes_ok=true;running=selected=&app0;
  pending=waiting_reply=tx_active=active=false;reply_packet=nullptr;update_open=false;ota_begins=0;
  memset(&record,0,sizeof(record));memset(&receiver,0,sizeof(receiver));
  WiFi.current=0;Serial.input.clear();board.inhibit=false;
}
void arm(char* reply){assert(handleCommand("start loraota 912.000 10",reply));assert(!strncmp(reply,"OK loraota",10));}
int main() {
  assert(OTA_TARGET_ID==TEST_BOARD);
  assert(installed());
  app1.address+=0x10000;assert(!installed());app1.address-=0x10000;
  running=&app1;assert(installed());
  char second[160];arm(second);assert(validRecord(record));
  assert(configureRadio(true) && configureRadio(false));
  // Restore the board's PA/RX path even on a failed start or missing IRQ.
  uint8_t probe=0;
  assert(send(&probe,1,10));
  radio.start_result=-1;
  assert(!send(&probe,1,10));
  radio.start_result=0;irq_ready=false;
  assert(!send(&probe,1,10));
  irq_ready=true;
  assert(board.before==3 && board.after==3);
  char reply[160];mesh::Packet packet,other;
  reset();arm(reply);waitForQueuedReply();fake_clock=119999;loop();assert(isPending()&&fake_nv.empty());
  fake_clock=120000;loop();assert(!isPending()&&!board.inhibit);
  reset();arm(reply);waitForQueuedReply();bindQueuedReply(&other,"unrelated");
  fake_clock=20000;replyTxComplete(&other,true);assert(waiting_reply);
  bindQueuedReply(&packet,reply);packet.hash[0]=1;replyTxComplete(&packet,true);assert(waiting_reply);
  packet.hash[0]=0;replyTxComplete(&packet,true);assert(!waiting_reply);
  fake_clock=29999;loop();assert(isPending()&&fake_nv.empty());
  fake_clock=30000;Serial.input="cancel loraota\n";
  bool restarted=false;try{loop();}catch(Restart&){restarted=true;}
  assert(restarted&&fake_nv.empty()&&selected==running&&ota_begins==0);
  reset();arm(reply);waitForReply(&packet);replyTxComplete(&packet,false);assert(!isPending());
  reset();fake_clock=0xfffffff0u;arm(reply);fake_clock=9983;loop();assert(isPending());
  fake_clock=9984;Serial.input="cancel loraota\n";try{loop();assert(false);}catch(Restart&){}
  reset();arm(reply);fake_clock=10000;nv_writes_ok=false;loop();assert(!isPending()&&ota_begins==0);
  // Failed session persistence MUST prevent any inactive-slot erase.
  reset();arm(reply);lota_manifest_t m{};m.size=2048;
  nv_writes_ok=false;assert(!storageBegin(nullptr,&m)&&ota_begins==0);
  nv_writes_ok=true;assert(storageBegin(nullptr,&m)&&ota_begins==1&&destination!=running);
  SessionRecord saved{};assert(nv.getBytes("session",&saved,sizeof(saved))==sizeof(saved));
  assert(validRecord(saved)&&saved.recovery==1&&saved.origin==running->address);
  uint8_t bytes[224]{};assert(storageWrite(nullptr,0,bytes,sizeof(bytes)));
  assert(storageMatches(nullptr,0,bytes,sizeof(bytes)));bytes[0]=1;assert(!storageMatches(nullptr,0,bytes,sizeof(bytes)));
  // Reset into the ORIGINAL slot recovers the session; USB can cancel safely.
  Serial.input="cancel loraota\n";try{bootRecovery();assert(false);}catch(Restart&){}
  assert(selected==running&&fake_nv.empty());
  // A NEW slot does not consume the old session until setup confirms success.
  reset();arm(reply);record.recovery=1;assert(saveRecord());running=&app1;
  bootRecovery();assert(!fake_nv.empty());bootComplete();assert(fake_nv.empty());
  puts("PASS: actual controller with mocked SDK: RCLI reply identity/queue expiry/TX grace/wrap, cancellation, NVS failure before erase, inactive-slot writes, reset recovery, new-app session cleanup");
}
