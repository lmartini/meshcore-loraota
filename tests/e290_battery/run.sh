#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
binary=$(mktemp)
trap 'rm -f "$binary"' EXIT HUP INT TERM
${CXX:-c++} -std=c++11 -Wall -Wextra -Werror \
 -Itests/e290_battery/stubs -Iexamples/companion_radio tests/e290_battery/test.cpp -o "$binary"
"$binary"
companion="-DENABLE_WIFI_INTERFACE -DBLE_PIN_CODE=123456 -DMESHCORE_LORA_OTA_COMPANION"
for flags in '-DE290_REPEATER' '-DE290_REPEATER -DHELTEC_E290_2W=1' "$companion" "$companion -DHELTEC_E290_2W=1"; do
 ${CXX:-c++} -std=c++11 -Wall -Wextra -Werror -DESP32 -DVision_Master_E290 \
  -DDISPLAY_CLASS=MockDisplay $flags \
  -Itests/e290_battery/hardware_stubs -Itests/e290_battery/stubs \
  tests/e290_battery/hardware_test.cpp -o "$binary"
 "$binary"
done
