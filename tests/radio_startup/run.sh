#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
for board in RAK_4631 RAK_3401 GAT562_30S_MESH_KIT EBYTE_E22_900M33S; do
  binary=$(mktemp)
  trap 'rm -f "$binary"' EXIT HUP INT TERM
  c++ -std=c++11 -Wall -Wextra -Werror -DNRF52_PLATFORM -DHAS_EXTERNAL_WATCHDOG -D"$board" \
    -Iradio_startup/stubs -I../src radio_startup/test.cpp -o "$binary"
  "$binary"
  rm -f "$binary"
done
