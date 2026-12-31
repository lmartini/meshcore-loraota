#include "Speed.h"
#include <cassert>
#include <cstdio>
using namespace hsm;

struct Replay : Speed {
  Replay() { assert(configure(15,31)); }
  void ack(unsigned count, bool repaired = false) {
    while (count--) {
      assert(!pending);
      retire(!repaired, level);
      repaired = false;
      progress(true);
    }
  }
  void change(Time at = 0) {
    assert(activate(at, target));
    printf("%d", level);
  }
  void recovery() {
    assert(!eligible(12 * Second - 1));
    change(12 * Second);
    progress(true);
    change(12 * Second);
  }
};

int main() {
  Replay f;
  f.ack(1);
  f.change();
  for (int i = 0; i < 4; ++i) { f.expired(0,1); f.ack(2,true); }
  f.expired(0,1);
  f.change();
  f.ack(19,true);
  f.expired(0,1);
  f.ack(21,true);
  f.change();
  f.ack(50);
  printf("%d", f.target);
  f.trial(0,true);
  f.trial(0,true);
  assert(!f.eligible(0));
  f.trial(0,false);
  f.recovery();
  f.ack(50);
  for (int i = 0; i < 3; ++i) f.trial(0,true);
  f.change();
  puts("");

  Replay g;
  g.progress(true);
  printf("%d", g.target);
  g.recover(0,true);
  g.recovery();
  puts("");

  Replay h;
  for (int i = 1; i <= 10; ++i) h.expired(0,i);
  h.change(12 * Second);
  h.ack(1);
  assert(!h.pending);
  puts("");
}
