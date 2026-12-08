#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
binary=$(mktemp)
trap 'rm -f "$binary"' EXIT HUP INT TERM
${CXX:-c++} -std=c++11 -Wall -Wextra -Werror -Itests/battery_guard/stubs -Isrc \
  tests/battery_guard/test.cpp -o "$binary"
"$binary"

for flags in "" "-DEBYTE_E22_900M33S"; do
  ${CXX:-c++} -std=c++11 -Wall -Wextra -Werror $flags -Itests/battery_guard/stubs -Isrc \
    tests/battery_guard/external.cpp -o "$binary"
  "$binary"
done
