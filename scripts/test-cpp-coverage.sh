#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build="$root/build/coverage"
rm -rf "$build"
mkdir -p "$build"

coverage_cxx="${COVERAGE_CXX:-g++}"
"$coverage_cxx" -std=c++20 --coverage -O0 -g -Wall -Wextra -Wpedantic \
  "$root/src/sextant.cpp" -o "$build/sextant"
"$coverage_cxx" -std=c++20 --coverage -O0 -g -Wall -Wextra -Wpedantic \
  "$root/test/sextant-doctest.cpp" -o "$build/sextant-doctest"

"$build/sextant-doctest" --no-version
sh "$root/scripts/golden-runner.sh" "$build/sextant" plan
SEXTANT_BIN="$build/sextant" sh "$root/test/cli.test.sh"
SEXTANT_BIN="$build/sextant" sh "$root/test/submodules.test.sh"

gcovr --root "$root" \
  --filter 'src/sextant.cpp' \
  --exclude-throw-branches --exclude-unreachable-branches \
  --exclude-noncode-lines \
  --fail-under-line 100 --fail-under-branch 100 --fail-under-function 100 \
  --txt-metric line --txt --print-summary \
  "$build"
