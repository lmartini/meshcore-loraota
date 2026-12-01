#include <helpers/CLIReboot.h>
#include <assert.h>
#include <limits.h>
#include <iostream>

int main() {
  constexpr uint32_t EPOCH = 1767225600u; // 2026-01-01 00:00:00 UTC
  char reply[160] = {};
  unsigned checks = 0;
  {
    CLIReboot reboot;
    assert(!reboot.due(0) && !reboot.due(UINT32_MAX));
    assert(!reboot.handle("get name", reply, true, 100, EPOCH));
    assert(!reboot.due(10000)); ++checks;
  }
  {
    CLIReboot reboot;
    assert(reboot.handle("reboot", reply, true, 100, EPOCH));
    assert(!strcmp(reply, "OK reboot in 5s; requested=2026-01-01T00:00:00Z"));
    assert(!reboot.due(100) && !reboot.due(5099));
    assert(reboot.due(5100) && reboot.due(5101));
    assert(!reboot.resetsClock()); ++checks;
    // No packet allocation, TX-complete or peer ACK is needed to reach reboot.
    assert(reboot.due(50000)); ++checks;
  }
  {
    CLIReboot reboot;
    reboot.handle("clkreboot", reply, true, 50, EPOCH);
    assert(!strcmp(reply, "OK clkreboot in 5s; requested=2026-01-01T00:00:00Z"));
    assert(reboot.resetsClock() && !reboot.due(5049) && reboot.due(5050)); ++checks;
  }
  {
    CLIReboot reboot;
    reboot.handle("reboot", reply, true, 100, EPOCH);
    reboot.handle("clkreboot", reply, true, 5000, EPOCH + 100);
    assert(!strcmp(reply, "OK reboot pending; requested=2026-01-01T00:00:00Z; deadline unchanged"));
    assert(!reboot.resetsClock() && reboot.due(5100)); ++checks;
  }
  {
    CLIReboot reboot;
    reboot.handle("clkreboot", reply, true, 100, EPOCH);
    reboot.handle("reboot", reply, true, 200, EPOCH - 100);
    assert(reboot.resetsClock() && reboot.due(5100)); ++checks;
  }
  {
    CLIReboot reboot;
    uint32_t start = UINT32_MAX - 1000;
    reboot.handle("reboot", reply, true, start, EPOCH);
    assert(!reboot.due(uint32_t(start + 4999u)));
    assert(reboot.due(uint32_t(start + 5000u))); ++checks;
  }
  {
    CLIReboot reboot;
    assert(reboot.handle("reboot", reply, false, 100, EPOCH));
    assert(!strcmp(reply, "ERR admin only") && !reboot.due(10000)); ++checks;
    reboot.handle("reboot", reply, true, 200, EPOCH);
    reboot.handle("clkreboot", reply, false, 5000, EPOCH);
    assert(reboot.due(5200) && !reboot.resetsClock()); ++checks;
  }
  {
    CLIReboot reboot;
    for (auto command : {"reboot now", "rebooting", "clkrebootX", "clkreboot 8"}) {
      assert(reboot.handle(command, reply, true, 100, EPOCH));
      assert(!strncmp(reply, "ERR use ", 8) && !reboot.due(10000));
    }
    assert(reboot.handle("reboot \t", reply, true, 100, EPOCH));
    assert(reboot.due(5100)); ++checks;
  }
  {
    CLIReboot reboot;
    char prefixed[160] = "ab|";
    reboot.handle("reboot", prefixed + 3, true, 100, EPOCH);
    assert(!strcmp(prefixed, "ab|OK reboot in 5s; requested=2026-01-01T00:00:00Z")); ++checks;
  }
  {
    CLIReboot reboot;
    reboot.handle("reboot", reply, true, 100, EPOCH);
    reboot.handle("reboot", reply, true, 5200, EPOCH + 500);
    assert(reboot.due(5200)); ++checks;
  }
  std::cout << checks << " CLI reboot scenarios passed\n";
}
