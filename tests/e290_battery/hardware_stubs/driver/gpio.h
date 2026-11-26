#pragma once
using gpio_num_t=int;
extern bool held[50],deep_hold;
inline void gpio_hold_dis(int p){held[p]=false;}
inline void gpio_hold_en(int p){held[p]=true;}
inline void gpio_deep_sleep_hold_en(){deep_hold=true;}
inline void gpio_deep_sleep_hold_dis(){deep_hold=false;}
