#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p "$root/build"
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -Wpedantic \
  "$root/src/sextant-detect.cpp" -o "$root/build/sextant-detect"
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -Wpedantic \
  "$root/src/sextant-detect-stream.cpp" -o "$root/build/sextant-detect-stream"
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -Wpedantic \
  "$root/src/sextant-baseline.cpp" -o "$root/build/sextant-baseline"

LIBGIT2_CFLAGS=$(pkg-config --cflags libgit2)
LIBGIT2_LIBS=$(pkg-config --libs libgit2)
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -Wpedantic \
  $LIBGIT2_CFLAGS "$root/src/sextant-detect-libgit2.cpp" \
  -o "$root/build/sextant-detect-libgit2" $LIBGIT2_LIBS
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -Wpedantic \
  $LIBGIT2_CFLAGS "$root/src/sextant-detect-libgit2-stream.cpp" \
  -o "$root/build/sextant-detect-libgit2-stream" $LIBGIT2_LIBS
