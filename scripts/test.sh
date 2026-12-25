#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

sh "$root/scripts/build-cpp.sh"
sh "$root/scripts/test-cpp.sh"
sh "$root/scripts/golden-runner.sh" "$root/build/sextant"
sh "$root/test/golden-runner.test.sh"
