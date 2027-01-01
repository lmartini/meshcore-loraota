#!/bin/sh
# From the repository root: sh tests/discovery/run.sh
set -eu
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
"${CXX:-c++}" -std=c++17 -Isrc -Itest/mocks src/Packet.cpp src/Utils.cpp tests/discovery/native.cpp -o "$out/check"
"$out/check"
