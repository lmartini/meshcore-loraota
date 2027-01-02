// SPDX-License-Identifier: MIT
#pragma once
#ifdef HSM_OTA_CONTROLLER
extern bool startHsmMenu();
#endif
namespace companion_ota {
// Both drawing and button dispatch use this same ordered list.
enum class Action { Find, Hsm, Usb, Return, Saved, Frequency, Boost, Format };
struct MenuItem { Action action; const char* label; };
static constexpr MenuItem items[] = {
  {Action::Find,"Find receivers"},
#ifdef HSM_OTA_CONTROLLER
  {Action::Hsm,"HSM LoRaOTA"},
#endif
  {Action::Usb,"USB file transfer"},
  {Action::Return,"Return to companion"},
  {Action::Saved,"Saved sessions"},
  {Action::Frequency,"Frequency"},
  {Action::Boost,"FSK boost"},
  {Action::Format,"Format storage"}
};
static constexpr unsigned menuSize=sizeof(items)/sizeof(items[0]);
}
