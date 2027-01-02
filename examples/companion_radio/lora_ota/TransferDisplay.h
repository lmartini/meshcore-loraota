// SPDX-License-Identifier: MIT
#pragma once
#include "TransferView.h"
#ifdef ESP32
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#else
#include <FreeRTOS.h>
#include <queue.h>
#include <task.h>
#endif

namespace companion_ota {
// Single producer, single display owner. Queue capacity is exactly one.
// Completion is published AFTER panel I/O, not when the worker takes a frame.
class TransferDisplay {
  StaticQueue_t storage;
  uint8_t buffer[sizeof(TransferView)];
  QueueHandle_t queue=nullptr;
  StaticTask_t task;
  TaskHandle_t worker=nullptr;
#ifdef ESP32
  StackType_t stack[5120/sizeof(StackType_t)];
#else
  StackType_t stack[896];
#endif
  uint32_t issued=0, completed=0, wanted=0;
  using Paint = void (*)(const TransferView&);
  Paint paint=nullptr;

  static void run(void* context) {
    auto& self=*static_cast<TransferDisplay*>(context);
    TransferView frame;
    for (;;) {
      if (xQueueReceive(self.queue,&frame,portMAX_DELAY)!=pdPASS) continue;
      if (__atomic_load_n(&self.wanted,__ATOMIC_ACQUIRE)==frame.serial) self.paint(frame);
      __atomic_store_n(&self.completed,frame.serial,__ATOMIC_RELEASE);
    }
  }
public:
  void begin(Paint fn) {
    if (worker) return;
    paint=fn;
    queue=xQueueCreateStatic(1,sizeof(TransferView),buffer,&storage);
    if (!queue) return;
#ifdef ESP32
    // ESP-IDF measures stack sizes in bytes. Arduino loop runs on core 1.
    worker=xTaskCreateStaticPinnedToCore(run,"ota-ui",sizeof(stack),this,
                                          tskIDLE_PRIORITY,stack,&task,0);
#else
    // Adafruit disables time slicing. Its loop yields at the end of each
    // iteration. A lower priority task could starve for the entire transfer.
    worker=xTaskCreateStatic(run,"ota-ui",sizeof(stack)/sizeof(stack[0]),this,
                             TASK_PRIO_LOW,stack,&task);
#endif
  }
  bool inWorker() const { return worker && xTaskGetCurrentTaskHandle()==worker; }
  void post(TransferView& frame) {
    if (!worker) return;  // keep RF running even without a display
    frame.serial=++issued;
    __atomic_store_n(&wanted,issued,__ATOMIC_RELEASE);
    xQueueOverwrite(queue,&frame);
  }
  bool pending() const { return __atomic_load_n(&completed,__ATOMIC_ACQUIRE)!=issued; }
  bool release() {
    // Discard a queued progress frame. Poll for an in-flight frame instead
    // of waiting in the radio loop or letting it overwrite the result.
    __atomic_store_n(&wanted,0,__ATOMIC_RELEASE);
    return !pending();
  }
};
}
