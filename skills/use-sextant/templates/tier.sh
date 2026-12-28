#!/bin/sh
# Template for <subproject>/test/tier<N>.sh.
# Replace <subproject>, <N>, MYPROJECT, myproject, and the placeholder failure
# with this tier's commands.
set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$repo_root"

# Remove these build_dir lines if the project does not use a build directory.
# The env override lets local runs and CI share a cache while keeping relative
# defaults anchored at the repository root.
build_dir=${MYPROJECT_CI_BUILD_DIR:-build/ci-myproject}
case $build_dir in
/*) ;;
*) build_dir="$repo_root/$build_dir" ;;
esac

fail() {
   printf '%s/tier%s: %s\n' '<subproject>' '<N>' "$1" >&2
   exit 1
}

# Configure and build this tier's inputs in "$build_dir", then run its checks
# from the repository root. Every CI tier job starts from a fresh checkout, so
# do not rely on artifacts produced by an earlier tier job.
fail "tier <N> is not implemented"
