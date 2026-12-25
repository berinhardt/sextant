#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build="$root/build/coverage"
rm -rf "$build"
mkdir -p "$build"

"${CXX:-c++}" -std=c++20 --coverage -O0 -g -Wall -Wextra -Wpedantic \
  "$root/test/sextant-doctest.cpp" -o "$build/sextant-doctest"
"$build/sextant-doctest" --no-version

gcovr --root "$root" \
  --filter 'src/sextant-detect.cpp' \
  --exclude-throw-branches --exclude-unreachable-branches \
  --fail-under-line 100 --fail-under-branch 100 --fail-under-function 100 \
  --txt-metric line --txt --print-summary
