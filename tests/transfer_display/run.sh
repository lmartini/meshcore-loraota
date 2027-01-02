#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
# The host harness supplies the task and queue primitives.
touch "$out/FreeRTOS.h" "$out/task.h" "$out/queue.h"
for mode in legacy hsm; do
  flags=
  if [ "$mode" = hsm ]; then flags=-DHSM_OTA_CONTROLLER; fi
  "${CXX:-c++}" -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -pthread -I"$out" -Isrc \
    -Iexamples/companion_radio/lora_ota $flags tests/transfer_display/native.cpp -o "$out/check"
  "$out/check"
done
s=examples/simple_sensor/lora_sender
c=examples/companion_radio/lora_ota
"${CXX:-c++}" -std=c++11 -Wall -Wextra -Werror -I"$c" -DMESHCORE_LORA_OTA_COMPANION -DHSM_V4_OTA \
  tests/transfer_display/return.cpp "$c/Sessions.cpp" "$s/Protocol.cpp" "$s/Sha256.cpp" -o "$out/return"
"$out/return"
