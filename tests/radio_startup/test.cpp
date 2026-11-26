#include <helpers/RadioStartup.h>
#include <iostream>
Wdt watchdog;
uint32_t fake_ms=0;
TickType_t fake_ticks=0;
uint64_t elapsed_ms=0;
unsigned reset_low=0;
std::vector<uint32_t> sleeps;
SerialMock Serial;
SpiMock SPI;
FakeRadio radio;
FakeBoard board;
WatchdogMock external_watchdog;
std::vector<bool> init_results;
std::vector<uint64_t> attempts;
bool radio_init() {
  assert(board.deferred && board.powered);
  assert(board.readings[board.reads-1] > 3300);
  attempts.push_back(elapsed_ms);
  assert(attempts.size() <= init_results.size());
  return init_results[attempts.size()-1];
}
void reset(std::vector<uint16_t> voltages, std::vector<bool> results) {
  watchdog=Wdt{}; fake_ms=0; fake_ticks=0; elapsed_ms=0; reset_low=0; sleeps.clear();
  SPI=SpiMock{}; radio=FakeRadio{}; board=FakeBoard{};
  board.readings=voltages; init_results=results; attempts.clear();
  external_watchdog=WatchdogMock{};
  radio_startup::beginBoard();
}
int main() {
  using namespace radio_startup;
  reset({3301},{true}); beginRadio();
  assert(attempts == std::vector<uint64_t>{0} && sleeps.empty() && board.powered);
  reset({0,1000,3299,3300,3301},{true}); beginRadio();
  assert(attempts == std::vector<uint64_t>{4ULL*RETRY_MS});
  assert(radio.sleep_calls==0 && SPI.stops==0 && sleeps.size()==4*1800);
  reset({3800,3800,3800},{false,false,true}); beginRadio();
  assert((attempts==std::vector<uint64_t>{0,RETRY_MS,2ULL*RETRY_MS}));
  assert(radio.sleep_calls==2 && SPI.stops==2 && reset_low==0);
  reset({3800,3000,3300,3500},{false,true}); beginRadio();
  assert((attempts==std::vector<uint64_t>{0,3ULL*RETRY_MS}));
  assert(radio.sleep_calls==1);
  reset({3500,3500},{false,true}); radio.sleep_result=-1; beginRadio();
  assert(reset_low==1);
  reset({3000,3500},{true}); fake_ticks=UINT32_MAX-500; beginRadio();
  assert(attempts==std::vector<uint64_t>{RETRY_MS});
  assert(elapsed_ms==RETRY_MS);
  reset(std::vector<uint16_t>(101,3500),std::vector<bool>(101,false));
  try { beginRadio(); assert(false); } catch(const std::runtime_error&) {}
  assert(attempts.size()==101 && elapsed_ms==101ULL*RETRY_MS && !board.powered);
  assert(external_watchdog.calls>101*1800);
  std::cout << "PASS: strict voltage boundary, recovery, repeated failures, voltage recheck, sleep failure, wraparound, watchdog, 101 retries\n";
}
