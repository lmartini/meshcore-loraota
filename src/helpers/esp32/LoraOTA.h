// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
namespace mesh { class Packet; }
namespace esp32_lora_ota {
bool installed();
bool handleCommand(const char* command, char* reply);
bool isPending();
void waitForReply(const mesh::Packet* packet);
void waitForQueuedReply(); // RCLI builds the packet later in its loop
void bindQueuedReply(const mesh::Packet* packet, const char* text);
void replyTxComplete(const mesh::Packet* packet, bool success);
void transmitting(bool active);
void bootRecovery(); // after board.begin(), before normal radio/mesh setup
void bootComplete();
void loop();
}
