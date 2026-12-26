#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
binary=${SEXTANT_BIN:-"$root/build/sextant"}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/sextant-submodules-test-XXXXXX")
cleanup() {
  rm -rf "$tmp"
}
trap cleanup 0
trap 'cleanup; exit 1' HUP INT TERM

setup_config="$tmp/setup.gitconfig"
run_config="$tmp/run.gitconfig"
printf '%s\n' \
  '[user]' \
  '	name = Sextant Test' \
  '	email = sextant@example.test' \
  '[init]' \
  '	defaultBranch = main' \
  '[protocol "file"]' \
  '	allow = always' >"$setup_config"
printf '%s\n' \
  '[user]' \
  '	name = Sextant Test' \
  '	email = sextant@example.test' \
  '[init]' \
  '	defaultBranch = main' >"$run_config"
mkdir -p "$tmp/home"

gsetup() {
  GIT_CONFIG_GLOBAL=$setup_config GIT_CONFIG_NOSYSTEM=1 HOME="$tmp/home" git "$@"
}

grun() {
  GIT_CONFIG_GLOBAL=$run_config GIT_CONFIG_NOSYSTEM=1 HOME="$tmp/home" git "$@"
}

write_file() {
  path=$1
  content=$2
  mkdir -p "$(dirname "$path")"
  printf '%s\n' "$content" >"$path"
}

new_repo() {
  mkdir -p "$1"
  gsetup -C "$1" init -q
}

commit_file() {
  repo=$1
  file=$2
  content=$3
  message=$4
  write_file "$repo/$file" "$content"
  gsetup -C "$repo" add "$file"
  gsetup -C "$repo" commit -qm "$message"
}

run_sextant() {
  repo=$1
  shift
  set +e
  (
    cd "$repo"
    GIT_CONFIG_GLOBAL=$run_config GIT_CONFIG_NOSYSTEM=1 HOME="$tmp/home" \
      exec "$binary" submodules "$@"
  ) >"$tmp/stdout" 2>"$tmp/stderr"
  status=$?
  set -e
}

# A superproject with one relative-URL submodule is initialized from a fresh cache.
base="$tmp/basic"
new_repo "$base/group/foo"
commit_file "$base/group/foo" f one first
foo_sha=$(gsetup -C "$base/group/foo" rev-parse HEAD)

new_repo "$base/group/super"
commit_file "$base/group/super" README.md top super
gsetup -C "$base/group/super" remote add origin "$base/group/super-origin.git"
write_file "$base/group/super/.gitmodules" '[submodule "sub"]
	path = sub
	url = ../foo'
gsetup -C "$base/group/super" update-index --add \
  --cacheinfo "160000,$foo_sha,sub"
gsetup -C "$base/group/super" add .gitmodules
gsetup -C "$base/group/super" commit -qm submodule

store="$base/store"
run_sextant "$base/group/super" --store "$store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ ! -s "$tmp/stdout" ]
[ ! -s "$tmp/stderr" ]

cache=$(grun -C "$base/group/super" config --local --get submodule.sub.url)
store_real=$(CDPATH= cd -- "$store" && pwd -P)
base_real=$(CDPATH= cd -- "$base" && pwd -P)
source_real="$base_real/group/foo"
expected_key=$(printf '%s' "$source_real" | sha256sum | cut -d' ' -f1)
[ "$cache" = "$store_real/$expected_key.git" ]
[ "$(grun --git-dir="$cache" rev-parse --is-bare-repository)" = true ]
grun --git-dir="$cache" cat-file -e "$foo_sha^{commit}"
pin=$(grun --git-dir="$cache" rev-parse --verify \
  "refs/heads/sextant/commits/$foo_sha")
[ "$pin" = "$foo_sha" ]
[ "$(grun -C "$base/group/super/sub" rev-parse HEAD)" = "$foo_sha" ]
[ "$(cat "$base/group/super/sub/f")" = one ]

run_sextant "$base/group/super" "--store=$store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ ! -s "$tmp/stdout" ]
[ ! -s "$tmp/stderr" ]

# The cache is sufficient after the source repository and submodule checkout disappear.
rm -rf "$base/group/foo" "$base/group/super/sub" \
  "$base/group/super/.git/modules/sub"
grun -C "$base/group/super" config --remove-section submodule.sub
run_sextant "$base/group/super" --store "$store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ ! -s "$tmp/stdout" ]
[ ! -s "$tmp/stderr" ]
cache2=$(grun -C "$base/group/super" config --local --get submodule.sub.url)
[ "$cache2" = "$cache" ]
[ "$(grun -C "$base/group/super/sub" rev-parse HEAD)" = "$foo_sha" ]

# An existing cache is updated when the recorded commit is missing.
second="$tmp/second"
new_repo "$second/group/foo"
commit_file "$second/group/foo" f one first
first_sha=$(gsetup -C "$second/group/foo" rev-parse HEAD)
new_repo "$second/group/super"
commit_file "$second/group/super" README.md top super
gsetup -C "$second/group/super" remote add origin "$second/group/super-origin.git"
write_file "$second/group/super/.gitmodules" '[submodule "sub"]
	path = sub
	url = ../foo'
gsetup -C "$second/group/super" update-index --add \
  --cacheinfo "160000,$first_sha,sub"
gsetup -C "$second/group/super" add .gitmodules
gsetup -C "$second/group/super" commit -qm submodule

second_store="$second/store"
run_sextant "$second/group/super" --store "$second_store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
second_cache=$(grun -C "$second/group/super" config --local --get \
  submodule.sub.url)

commit_file "$second/group/foo" f two second
second_sha=$(gsetup -C "$second/group/foo" rev-parse HEAD)
commit_file "$second/group/foo" f three extra
gsetup -C "$second/group/super" update-index --cacheinfo \
  "160000,$second_sha,sub"
! grun --git-dir="$second_cache" cat-file -e "$second_sha^{commit}" \
  2>/dev/null

run_sextant "$second/group/super" --store "$second_store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ "$(grun -C "$second/group/super/sub" rev-parse HEAD)" = "$second_sha" ]
grun --git-dir="$second_cache" cat-file -e "$first_sha^{commit}"
grun --git-dir="$second_cache" cat-file -e "$second_sha^{commit}"
pin=$(grun --git-dir="$second_cache" rev-parse --verify \
  "refs/heads/sextant/commits/$second_sha")
[ "$pin" = "$second_sha" ]

# A failed fetch leaves the valid cache and checkout untouched.
commit_file "$second/group/foo" f four fourth
third_sha=$(gsetup -C "$second/group/foo" rev-parse HEAD)
gsetup -C "$second/group/super" update-index --cacheinfo \
  "160000,$third_sha,sub"
mv "$second/group/foo" "$second/group/foo-gone"
run_sextant "$second/group/super" --store "$second_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: ' "$tmp/stderr"
[ "$(grun -C "$second/group/super/sub" rev-parse HEAD)" = "$second_sha" ]
grun --git-dir="$second_cache" cat-file -e "$second_sha^{commit}"
! grun --git-dir="$second_cache" cat-file -e "$third_sha^{commit}" \
  2>/dev/null
! grun --git-dir="$second_cache" rev-parse --verify \
  "refs/heads/sextant/commits/$third_sha" >/dev/null 2>&1

# A missing source with no cache fails without publishing a partial cache.
missing="$tmp/missing"
new_repo "$missing/group/super"
commit_file "$missing/group/super" README.md top super
gsetup -C "$missing/group/super" remote add origin \
  "$missing/group/super-origin.git"
write_file "$missing/group/super/.gitmodules" '[submodule "sub"]
	path = sub
	url = ../absent'
gsetup -C "$missing/group/super" update-index --add \
  --cacheinfo "160000,$foo_sha,sub"
gsetup -C "$missing/group/super" add .gitmodules
gsetup -C "$missing/group/super" commit -qm submodule
missing_store="$missing/store"
run_sextant "$missing/group/super" --store "$missing_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: ' "$tmp/stderr"
[ ! -e "$missing/group/super/sub" ]
! grun -C "$missing/group/super" config --local --get submodule.sub.url \
  >/dev/null 2>&1
[ -z "$(find "$missing_store" -mindepth 1 -maxdepth 1 \
  ! -name '*.lock' -print)" ]

# A fetched source that does not contain the pinned commit fails cleanly.
absent="$tmp/absent-commit"
new_repo "$absent/group/foo"
commit_file "$absent/group/foo" f one first
absent_source=$(CDPATH= cd -- "$absent/group/foo" && pwd -P)
new_repo "$absent/group/super"
commit_file "$absent/group/super" README.md top super
write_file "$absent/group/super/.gitmodules" "[submodule \"sub\"]
	path = sub
	url = $absent_source"
gsetup -C "$absent/group/super" update-index --add \
  --cacheinfo "160000,1111111111111111111111111111111111111111,sub"
gsetup -C "$absent/group/super" add .gitmodules
gsetup -C "$absent/group/super" commit -qm submodule
absent_store="$absent/store"
run_sextant "$absent/group/super" --store "$absent_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: submodule commit 1111111111111111111111111111111111111111 not found' \
  "$tmp/stderr"
[ ! -e "$absent/group/super/sub" ]
[ -z "$(find "$absent_store" -mindepth 1 -maxdepth 1 \
  ! -name '*.lock' -print)" ]

# A direct fetch that reports success without fetching falls back to refs.
fallback="$tmp/fetch-fallback"
new_repo "$fallback/group/foo"
commit_file "$fallback/group/foo" f one first
fallback_first=$(gsetup -C "$fallback/group/foo" rev-parse HEAD)
new_repo "$fallback/group/super"
commit_file "$fallback/group/super" README.md top super
write_file "$fallback/group/super/.gitmodules" "[submodule \"sub\"]
	path = sub
	url = $fallback/group/foo"
gsetup -C "$fallback/group/super" update-index --add \
  --cacheinfo "160000,$fallback_first,sub"
gsetup -C "$fallback/group/super" add .gitmodules
gsetup -C "$fallback/group/super" commit -qm submodule
run_sextant "$fallback/group/super" --store "$fallback/store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
commit_file "$fallback/group/foo" f two second
fallback_second=$(gsetup -C "$fallback/group/foo" rev-parse HEAD)
gsetup -C "$fallback/group/super" update-index --cacheinfo \
  "160000,$fallback_second,sub"
mkdir -p "$fallback/bin"
real_git=$(command -v git)
{
  printf '#!/bin/sh\n'
  printf 'for arg in "$@"; do\n'
  printf '  case "$arg" in\n'
  printf '    *":refs/heads/sextant/commits/"*) exit 0 ;;\n'
  printf '  esac\n'
  printf 'done\n'
  printf 'exec "%s" "$@"\n' "$real_git"
} >"$fallback/bin/git"
chmod +x "$fallback/bin/git"
set +e
(
  cd "$fallback/group/super"
  PATH="$fallback/bin:$PATH" GIT_CONFIG_GLOBAL=$run_config \
    GIT_CONFIG_NOSYSTEM=1 HOME="$tmp/home" \
    "$binary" submodules --store "$fallback/store"
) >"$tmp/stdout" 2>"$tmp/stderr"
fallback_status=$?
set -e
if [ "$fallback_status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ "$(grun -C "$fallback/group/super/sub" rev-parse HEAD)" = "$fallback_second" ]

# A non-directory path at the cache key is rejected.
notdir="$tmp/cache-not-directory"
new_repo "$notdir/group/foo"
commit_file "$notdir/group/foo" f one first
notdir_source=$(CDPATH= cd -- "$notdir/group/foo" && pwd -P)
notdir_sha=$(gsetup -C "$notdir/group/foo" rev-parse HEAD)
new_repo "$notdir/group/super"
commit_file "$notdir/group/super" README.md top super
write_file "$notdir/group/super/.gitmodules" "[submodule \"sub\"]
	path = sub
	url = $notdir_source"
gsetup -C "$notdir/group/super" update-index --add \
  --cacheinfo "160000,$notdir_sha,sub"
gsetup -C "$notdir/group/super" add .gitmodules
gsetup -C "$notdir/group/super" commit -qm submodule
notdir_store="$notdir/store"
mkdir -p "$notdir_store"
notdir_key=$(printf '%s' "$notdir_source" | sha256sum | cut -d' ' -f1)
: >"$notdir_store/$notdir_key.git"
run_sextant "$notdir/group/super" --store "$notdir_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: cache path is not a directory: ' "$tmp/stderr"
[ ! -e "$notdir/group/super/sub" ]

# Relative URLs resolve against the current branch's remote, not always origin.
branch_remote="$tmp/branch-remote"
new_repo "$branch_remote/group/foo"
commit_file "$branch_remote/group/foo" f one first
branch_sha=$(gsetup -C "$branch_remote/group/foo" rev-parse HEAD)
new_repo "$branch_remote/super"
commit_file "$branch_remote/super" README.md top super
gsetup -C "$branch_remote/super" remote add upstream \
  "$branch_remote/group/super-origin.git"
gsetup -C "$branch_remote/super" remote add origin \
  "$branch_remote/wrong/super-origin.git"
gsetup -C "$branch_remote/super" config branch.main.remote upstream
write_file "$branch_remote/super/.gitmodules" '[submodule "sub"]
	path = sub
	url = ../foo'
gsetup -C "$branch_remote/super" update-index --add \
  --cacheinfo "160000,$branch_sha,sub"
gsetup -C "$branch_remote/super" add .gitmodules
gsetup -C "$branch_remote/super" commit -qm submodule
run_sextant "$branch_remote/super" --store "$branch_remote/store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ "$(grun -C "$branch_remote/super/sub" rev-parse HEAD)" = "$branch_sha" ]

# An already-initialized submodule fetches missing commits from the cache without rewriting its remote.
pre="$tmp/preinitialized"
new_repo "$pre/group/foo"
commit_file "$pre/group/foo" f one first
pre_sha=$(gsetup -C "$pre/group/foo" rev-parse HEAD)
for name in super-one super-two; do
  new_repo "$pre/group/$name"
  commit_file "$pre/group/$name" README.md top super
  gsetup -C "$pre/group/$name" remote add origin \
    "$pre/group/super-origin.git"
  write_file "$pre/group/$name/.gitmodules" '[submodule "sub"]
	path = sub
	url = ../foo'
  gsetup -C "$pre/group/$name" add .gitmodules
done
gsetup -C "$pre/group/super-one" update-index --add \
  --cacheinfo "160000,$pre_sha,sub"
gsetup -C "$pre/group/super-one" commit -qm submodule
gsetup -C "$pre/group/super-one" submodule update --init -- sub \
  >/dev/null 2>&1
[ "$(grun -C "$pre/group/super-one/sub" remote get-url origin)" = \
  "$pre/group/foo" ]

commit_file "$pre/group/foo" f two second
pre_next_sha=$(gsetup -C "$pre/group/foo" rev-parse HEAD)
gsetup -C "$pre/group/super-two" update-index --add \
  --cacheinfo "160000,$pre_next_sha,sub"
gsetup -C "$pre/group/super-two" commit -qm submodule
run_sextant "$pre/group/super-two" --store "$pre/store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi

rm -rf "$pre/group/foo"
gsetup -C "$pre/group/super-one" update-index --cacheinfo \
  "160000,$pre_next_sha,sub"
run_sextant "$pre/group/super-one" --store "$pre/store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ "$(grun -C "$pre/group/super-one/sub" rev-parse HEAD)" = "$pre_next_sha" ]
[ "$(grun -C "$pre/group/super-one/sub" remote get-url origin)" = \
  "$pre/group/foo" ]

# Nested submodules use the cache and resolve relative URLs against the original parent URL.
recursive="$tmp/recursive"
new_repo "$recursive/group/bar"
commit_file "$recursive/group/bar" f inner inner
bar_sha=$(gsetup -C "$recursive/group/bar" rev-parse HEAD)

new_repo "$recursive/group/foo"
commit_file "$recursive/group/foo" f outer outer
write_file "$recursive/group/foo/.gitmodules" '[submodule "inner"]
	path = inner
	url = ../bar'
gsetup -C "$recursive/group/foo" update-index --add \
  --cacheinfo "160000,$bar_sha,inner"
gsetup -C "$recursive/group/foo" add .gitmodules
gsetup -C "$recursive/group/foo" commit -qm inner
foo_outer_sha=$(gsetup -C "$recursive/group/foo" rev-parse HEAD)

new_repo "$recursive/super"
commit_file "$recursive/super" README.md top super
gsetup -C "$recursive/super" remote add origin ../group/super-origin.git
write_file "$recursive/super/.gitmodules" '[submodule "sub"]
	path = sub
	url = ../foo'
gsetup -C "$recursive/super" update-index --add \
  --cacheinfo "160000,$foo_outer_sha,sub"
gsetup -C "$recursive/super" add .gitmodules
gsetup -C "$recursive/super" commit -qm submodule

recursive_store="$recursive/store"
run_sextant "$recursive/super" --store "$recursive_store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ "$(grun -C "$recursive/super/sub" rev-parse HEAD)" = "$foo_outer_sha" ]
[ "$(grun -C "$recursive/super/sub/inner" rev-parse HEAD)" = "$bar_sha" ]
outer_cache=$(grun -C "$recursive/super" config --local --get \
  submodule.sub.url)
inner_cache=$(grun -C "$recursive/super/sub" config --local --get \
  submodule.inner.url)
[ -d "$outer_cache" ]
[ -d "$inner_cache" ]
[ "$outer_cache" != "$inner_cache" ]
grun --git-dir="$outer_cache" cat-file -e "$foo_outer_sha^{commit}"
grun --git-dir="$inner_cache" cat-file -e "$bar_sha^{commit}"
[ "$(grun --git-dir="$inner_cache" rev-parse --verify \
  "refs/heads/sextant/commits/$bar_sha")" = "$bar_sha" ]

# Nested submodule caches work offline and survive checkout removal.
rm -rf "$recursive/group/foo" "$recursive/group/bar" \
  "$recursive/super/sub" "$recursive/super/.git/modules/sub"
grun -C "$recursive/super" config --remove-section submodule.sub
run_sextant "$recursive/super" --store "$recursive_store"
if [ "$status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ "$(grun -C "$recursive/super/sub" rev-parse HEAD)" = "$foo_outer_sha" ]
[ "$(grun -C "$recursive/super/sub/inner" rev-parse HEAD)" = "$bar_sha" ]

# Concurrent runs sharing a cache entry serialize the clone through the per-entry lock.
locking="$tmp/locking"
new_repo "$locking/group/foo"
commit_file "$locking/group/foo" f one first
lock_sha=$(gsetup -C "$locking/group/foo" rev-parse HEAD)
for name in one two; do
  new_repo "$locking/$name"
  commit_file "$locking/$name" README.md top "$name"
  gsetup -C "$locking/$name" remote add origin "$locking/group/super-origin.git"
  write_file "$locking/$name/.gitmodules" '[submodule "sub"]
	path = sub
	url = ../foo'
  gsetup -C "$locking/$name" update-index --add \
    --cacheinfo "160000,$lock_sha,sub"
  gsetup -C "$locking/$name" add .gitmodules
  gsetup -C "$locking/$name" commit -qm submodule
done

mkdir -p "$locking/bin"
real_git=$(command -v git)
{
  printf '#!/bin/sh\n'
  printf 'for arg in "$@"; do\n'
  printf '  case "$arg" in\n'
  printf '    clone|fetch) sleep 1 ;;\n'
  printf '  esac\n'
  printf 'done\n'
  printf 'exec "%s" "$@"\n' "$real_git"
} >"$locking/bin/git"
chmod +x "$locking/bin/git"

run_locking() {
  repo=$1
  stdout_path=$2
  stderr_path=$3
  (
    cd "$repo"
    PATH="$locking/bin:$PATH" GIT_CONFIG_GLOBAL=$run_config \
      GIT_CONFIG_NOSYSTEM=1 HOME="$tmp/home" \
      "$binary" submodules --store "$locking/store"
  ) >"$stdout_path" 2>"$stderr_path"
}

set +e
run_locking "$locking/one" "$tmp/one.out" "$tmp/one.err" &
pid_one=$!
run_locking "$locking/two" "$tmp/two.out" "$tmp/two.err" &
pid_two=$!
wait "$pid_one"
one_status=$?
wait "$pid_two"
two_status=$?
set -e
if [ "$one_status" -ne 0 ] || [ "$two_status" -ne 0 ]; then
  cat "$tmp/one.out" "$tmp/one.err" "$tmp/two.out" "$tmp/two.err" >&2
  exit 1
fi
one_cache=$(grun -C "$locking/one" config --local --get submodule.sub.url)
two_cache=$(grun -C "$locking/two" config --local --get submodule.sub.url)
[ "$one_cache" = "$two_cache" ]
[ "$(grun -C "$locking/one/sub" rev-parse HEAD)" = "$lock_sha" ]
[ "$(grun -C "$locking/two/sub" rev-parse HEAD)" = "$lock_sha" ]
