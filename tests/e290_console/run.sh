#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
"${CXX:-c++}" -std=c++11 -Isrc tests/e290_console/native.cpp -o "$out/check"
"$out/check"
