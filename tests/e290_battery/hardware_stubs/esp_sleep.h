#pragma once
#include <stdint.h>
enum {ESP_RST_POWERON=1,ESP_RST_DEEPSLEEP,ESP_RST_SW,ESP_SLEEP_WAKEUP_TIMER=10,ESP_SLEEP_WAKEUP_ALL=11};
extern int reset_reason,wake_cause;
extern uint64_t sleep_us;
inline int esp_reset_reason(){return reset_reason;}
inline int esp_sleep_get_wakeup_cause(){return wake_cause;}
inline void esp_sleep_disable_wakeup_source(int){}
inline void esp_sleep_enable_timer_wakeup(uint64_t us){sleep_us=us;}
struct Sleeping {};
[[noreturn]] inline void esp_deep_sleep_start(){throw Sleeping{};}
