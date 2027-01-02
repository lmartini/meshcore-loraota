// SPDX-License-Identifier: MIT
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <string>
#include <vector>
#include "SenderMenu.h"
#include "TransferView.h"

using namespace companion_ota;
using namespace std;
ColorVal UIColor::primary_txt=1, UIColor::window_bkg=0;
struct Panel : DisplayDriver {
  bool ink;
  int x=0,y=0,cell;
  vector<string> lines;
  Panel(int w,int h,bool paper=false): DisplayDriver(w,h), ink(paper), cell(w==72?5:6) {}
  bool isEink() override {return ink;}
  bool isOn() override {return true;}
  void turnOn() override {}
  void turnOff() override {}
  void clear() override {}
  void startFrame(ColorVal) override {lines.clear();}
  void setTextSize(int) override {}
  void setColor(ColorVal) override {}
  void setCursor(int a,int b) override {x=a;y=b;}
  void fillRect(int,int,int,int) override {}
  void drawRect(int,int,int,int) override {}
  void drawXbm(int,int,const uint8_t*,int,int) override {}
  uint16_t getTextWidth(const char* s) override {return cell*strlen(s);}
  void print(const char* s) override {
    assert(x>=0 && x+getTextWidth(s)<=width() && y>=0 && y+8<=height());
    lines.emplace_back(s);
  }
  void endFrame() override {}
};

using StackType_t=uint32_t;
using StaticTask_t=thread;
using TaskHandle_t=thread*;
struct StaticQueue_t {
  mutex lock;
  condition_variable changed;
  TransferView frame;
  bool waiting=false,stop=false;
};
using QueueHandle_t=StaticQueue_t*;
static QueueHandle_t queueHandle;
struct Stop {};
enum {TASK_PRIO_LOW=1,portMAX_DELAY=1000,pdPASS=1};
static thread worker;
QueueHandle_t xQueueCreateStatic(int n,size_t size,uint8_t*,QueueHandle_t q) {
  assert(n==1 && size==sizeof(TransferView));
  return queueHandle=q;
}
void xQueueOverwrite(QueueHandle_t q,TransferView* frame) {
  lock_guard<mutex> lock(q->lock);
  q->frame=*frame;
  q->waiting=true;
  q->changed.notify_one();
}
int xQueueReceive(QueueHandle_t q,TransferView* frame,int) {
  unique_lock<mutex> lock(q->lock);
  q->changed.wait(lock,[&]{return q->waiting || q->stop;});
  if(q->stop) throw Stop{};
  *frame=q->frame;
  q->waiting=false;
  return pdPASS;
}
TaskHandle_t xTaskCreateStatic(void (*run)(void*),const char*,int,void* arg,int,StackType_t*,StaticTask_t*) {
  worker=thread([=]{try {run(arg);} catch(Stop&) {}});
  return &worker;
}
TaskHandle_t xTaskGetCurrentTaskHandle() {return this_thread::get_id()==worker.get_id()?&worker:nullptr;}
#include "TransferDisplay.h"

static TransferDisplay screen;
static mutex panel;
static condition_variable painted;
static bool hold=true;
static vector<uint32_t> frames;
static void paint(const TransferView& f) {
  assert(screen.inWorker());
  unique_lock<mutex> lock(panel);
  frames.push_back(f.done);
  painted.notify_all();
  painted.wait(lock,[]{return !hold;});
}
int main() {
  int n=0;
  assert(items[n++].action==Action::Find);
#ifdef HSM_OTA_CONTROLLER
  assert(items[n++].action==Action::Hsm);
#endif
  assert(items[n++].action==Action::Usb);
  assert(items[n++].action==Action::Return);
  assert(items[menuSize-1].action==Action::Format);
  ViewTimer t;
  assert(t.due(UINT32_MAX-1999,true) && !t.due(UINT32_MAX,true) && t.due(0,true));
  assert(!t.due(499,false) && t.due(500,false));
  TransferView f{};
  assert(!f.percent());
  f.done=524288;f.total=1048576;f.seconds=754;f.signal=-101;f.noise=-115;
  strcpy(f.target,"A long name that must be clipped");
  assert(f.percent()==50);
  Panel oled(128,64), e290(296,128,true), m1(128,128,true), card(72,40);
  for(auto p : {&oled,&e290,&m1,&card}) f.draw(*p,"Hold to cancel");
  f.mode=3;f.hops=10;f.retries=7;f.snr=-2;f.period=42;f.renewals=3;
  for(auto p : {&oled,&e290}) {
    f.draw(*p,"Hold to cancel");
    assert(p->lines[0]=="HSM-3 10 hops 50%" && p->lines[2]=="524288/1048576 B");
    assert(p->lines[3]=="12:34  retry 7" && p->lines[4]=="L0 P42 ext 3");
    assert(p->lines[5]=="RX -101 SNR -2 dB");
  }
  f.done=UINT32_MAX;
  assert(f.percent()==100);
  screen.begin(paint);
  for(int trial=0;trial<2;trial++) {
    unique_lock<mutex> lock(panel);
    frames.clear();hold=true;
    f.done=1;screen.post(f);
    assert(painted.wait_for(lock,chrono::seconds(2),[]{return !frames.empty();}));
    // Keep a slow physical refresh in flight while the producer advances.
    for(int i=2;i<=1000;i++){f.done=i;screen.post(f);}
    assert(screen.pending());
    if(trial) assert(!screen.release());
    hold=false;painted.notify_all();lock.unlock();
    auto end=chrono::steady_clock::now()+chrono::seconds(2);
    while(screen.pending()) {assert(chrono::steady_clock::now()<end);this_thread::yield();}
    lock.lock();
    assert(frames.size()==(trial?1u:2u) && frames.front()==1 && frames.back()==(trial?1u:1000u));
  }
  {
    lock_guard<mutex> lock(queueHandle->lock);
    queueHandle->stop=true;queueHandle->changed.notify_one();
  }
  worker.join();
  puts("PASS menu, display bounds, HSM stats, timer wrap, slow panel and cancellation");
}
