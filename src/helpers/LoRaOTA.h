// SPDX-License-Identifier: MIT
#pragma once
#ifdef MESHCORE_ESP32_LORA_OTA
#include "esp32/LoraOTA.h"
namespace board_lora_ota = esp32_lora_ota;
#else
#include "nrf52/LoraOTA.h"
namespace board_lora_ota = nrf52_lora_ota;
#endif
