// SPDX-License-Identifier: MIT
#include "helpers/nrf52/LoraOTAParser.h"
#include <cassert>
#include <cstdio>
#include <cstring>

int main() {
  const lota_app_marker_t marker = {LOTA_APP_MARKER, LOTA_ABI, 3401u, LOTA_APP_START, 0};
  static_assert(sizeof(marker) == 32, "Application marker must occupy 32 bytes");
  assert(memcmp(marker.magic, "MeshCoreLoRaOTA1", 16) == 0);
  uint32_t hz, seconds;
  assert(lota_parse_command("start loraota 912.000 600", &hz, &seconds));
  assert(hz == 912000000 && seconds == 600);
  assert(lota_parse_command("start loraota 915.5 300", &hz, &seconds));
  assert(hz == 915500000 && seconds == 300);
  assert(lota_parse_command("start loraota 863 10", &hz, &seconds));
  assert(hz == 863000000 && seconds == 10);
  assert(lota_parse_command("start loraota 928.000000 3600", &hz, &seconds));
  assert(hz == 928000000 && seconds == 3600);
  assert(lota_parse_command("start loraota  912.123456  600  ", &hz, &seconds));
  assert(hz == 912123456 && seconds == 600);
  const char *bad[] = {"", "start", "start loraota", "start loraota ",
    "start loraota 912", "start loraota 912 0", "start loraota 912 9",
    "start loraota 912 3601", "start loraota 912 -1", "start loraota 912 +600",
    "start loraota -912 600", "start loraota nan 600", "start loraota 9.12e2 600",
    "start loraota 912.1234567 600", "start loraota 912. 600",
    "start loraota 862.999999 600", "start loraota 928.000001 600",
    "start loraota 912 600junk", "start loraota 912 600 extra",
    "start loraota 912 4294967296", "start loraota 4294967296 600",
    "start loraotaX 912 600", "start loraota 912\t600"};
  for (const char *command : bad) assert(!lota_parse_command(command, &hz, &seconds));
  lota_request_t r{};
  r.magic = LOTA_MAGIC; r.abi = LOTA_ABI; r.board = 4631;
  r.frequency_hz = 912000000; r.idle_seconds = 600; r.key[0] = 1;
  r.crc = lota_crc32(&r, offsetof(lota_request_t, crc));
  assert(lota_request_valid(&r, 4631));
  assert(!lota_request_valid(&r, 3401));
  r.frequency_hz++;
  assert(!lota_request_valid(&r, 4631));
  assert(lota_crc32("123456789", 9) == 0xcbf43926);
  puts("CLI parser, handoff CRC, and application marker tests passed");
}
