#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
tmp_dir=$(mktemp -d)
trap 'rm -rf "$tmp_dir"' EXIT HUP INT TERM
"${CXX:-c++}" -std=c++11 -Wall -Wextra -Werror \
  -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I tests/cli_reboot/stubs -I src tests/cli_reboot/test.cpp -o "$tmp_dir/test"
"$tmp_dir/test"
