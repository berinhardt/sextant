#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p "$root/build"

binary="$root/build/sextant-doctest"
"${CXX:-c++}" -std=c++20 -O0 -g -Wall -Wextra -Wpedantic \
  "$root/test/sextant-doctest.cpp" -o "$binary"
SEXTANT_RUN_DOCTEST=1 "$binary" --no-version
