/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
namespace mesh { class Packet; }
namespace nrf52_lora_ota {
bool installed();
bool bleDfuAvailable();
bool handleCommand(const char *command, char *reply);
void bootComplete();
void loop();
void transmitting(bool active);
bool isPending();
// Called only for the reply to a newly accepted remote OTA command.
// A null packet cancels the handoff (reply allocation failed).
void waitForReply(const mesh::Packet* packet);
void replyTxComplete(const mesh::Packet* packet, bool success);
}
