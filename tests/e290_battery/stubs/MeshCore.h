#pragma once
#include <stdint.h>
namespace mesh { struct MainBoard {
 uint16_t mv = 4000; unsigned reads = 0;
 uint16_t getBattMilliVolts() { ++reads; return mv; }
}; }
