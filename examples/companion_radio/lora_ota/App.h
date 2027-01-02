// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stddef.h>
class NodePrefs;
namespace companion_ota {
void begin(NodePrefs* prefs,void (*restoreUI)());
void loop(bool radio_quiescent);
#if defined(ESP32) && defined(Vision_Master_E290)
void prepareBatterySleep();
#endif
bool active();
bool displayPending();
bool displayWorker();
bool transitioning();
const char* notification();
bool command(const char* text,char* reply,size_t capacity);
void receivedSessionChannel(uint8_t channel,const char* text);
void sentCommand(const uint8_t peer[32],const char* text);
void receivedReply(const uint8_t peer[32],const char* name,const char* text);
}

#ifdef HSM_OTA_CONTROLLER
namespace hsm { namespace live { class TransferCLI; } }
namespace companion_ota {
#if defined(HSM_FILE_SOURCE) || defined(HSM_V4_OTA)
bool uploading();
#endif
void hsmPanel(hsm::live::TransferCLI&); }
#endif
