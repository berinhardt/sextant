#!/bin/sh
# Template for <subproject>/test/tier<N>.sh.
# Replace <subproject> and <N>, then replace the placeholder failure with this tier's commands.
set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$repo_root"

fail() {
   printf '%s/tier%s: %s\n' '<subproject>' '<N>' "$1" >&2
   exit 1
}

# Optional: resolve and create a per-subproject build directory using an env
# override, then run this tier's commands from the repository root. For example:
#   build_dir=${MYPROJECT_CI_BUILD_DIR:-build/ci-myproject}
#   case $build_dir in /*) ;; *) build_dir="$repo_root/$build_dir" ;; esac
#   make -C "$build_dir" check || fail "tests failed"
fail "tier <N> is not implemented"
