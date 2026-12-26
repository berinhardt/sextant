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
mkdir -p "$tmp/home" "$tmp/remotes"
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
printf '[url "file://%s/"]\n\tinsteadOf = https://git.example/\n' \
  "$tmp/remotes" >>"$setup_config"
printf '[url "file://%s/"]\n\tinsteadOf = https://git.example/\n' \
  "$tmp/remotes" >>"$run_config"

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

make_super() {
  repo=$1
  url=$2
  sha=$3
  new_repo "$repo"
  commit_file "$repo" README.md top super
  write_file "$repo/.gitmodules" "[submodule \"sub\"]
	path = sub
	url = $url"
  gsetup -C "$repo" update-index --add --cacheinfo "160000,$sha,sub"
  gsetup -C "$repo" add .gitmodules
  gsetup -C "$repo" commit -qm submodule
}

remove_submodule() {
  repo=$1
  rm -rf "$repo/sub" "$repo/.git/modules/sub"
  grun -C "$repo" config --remove-section submodule.sub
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

expect_success() {
  if [ "$status" -ne 0 ] || [ -s "$tmp/stdout" ] || [ -s "$tmp/stderr" ]; then
    cat "$tmp/stdout" "$tmp/stderr" >&2
    exit 1
  fi
}

cache_key() {
  printf '%s' "$1" | sha256sum | cut -d' ' -f1
}

# Local filesystem remotes are configured directly and do not use the cache.
local="$tmp/local"
new_repo "$local/group/foo"
commit_file "$local/group/foo" f one first
local_sha=$(gsetup -C "$local/group/foo" rev-parse HEAD)
make_super "$local/group/super" ../foo "$local_sha"
gsetup -C "$local/group/super" remote add origin "$local/group/super-origin.git"
local_store="$local/store"
run_sextant "$local/group/super" --store "$local_store"
expect_success
local_real=$(CDPATH= cd -- "$local" && pwd -P)
local_source="$local_real/group/foo"
[ "$(grun -C "$local/group/super" config --local --get submodule.sub.url)" = \
  "$local_source" ]
[ "$(grun -C "$local/group/super/sub" rev-parse HEAD)" = "$local_sha" ]
[ "$(cat "$local/group/super/sub/f")" = one ]
[ -z "$(find "$local_store" -mindepth 1 -print)" ]

# Local remotes are not cached: removing the source makes reinit fail.
rm -rf "$local/group/foo"
remove_submodule "$local/group/super"
run_sextant "$local/group/super" --store "$local_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: ' "$tmp/stderr"
[ ! -e "$local/group/super/sub" ]
[ -z "$(find "$local_store" -mindepth 1 -print)" ]

# file:// URLs are local remotes and are served directly.
local_file="$tmp/local-file"
new_repo "$local_file/foo"
commit_file "$local_file/foo" f one first
file_sha=$(gsetup -C "$local_file/foo" rev-parse HEAD)
file_url="file://$local_file/foo"
make_super "$local_file/super" "$file_url" "$file_sha"
file_store="$local_file/store"
run_sextant "$local_file/super" --store "$file_store"
expect_success
[ "$(grun -C "$local_file/super" config --local --get submodule.sub.url)" = \
  "$file_url" ]
[ "$(grun -C "$local_file/super/sub" rev-parse HEAD)" = "$file_sha" ]
[ -z "$(find "$file_store" -mindepth 1 -print)" ]

# Relative local URLs resolve against the current branch's remote, not always origin.
branch_remote="$tmp/branch-remote"
new_repo "$branch_remote/group/foo"
commit_file "$branch_remote/group/foo" f one first
branch_sha=$(gsetup -C "$branch_remote/group/foo" rev-parse HEAD)
make_super "$branch_remote/super" ../foo "$branch_sha"
gsetup -C "$branch_remote/super" remote add upstream \
  "$branch_remote/group/super-origin.git"
gsetup -C "$branch_remote/super" remote add origin \
  "$branch_remote/wrong/super-origin.git"
gsetup -C "$branch_remote/super" config branch.main.remote upstream
run_sextant "$branch_remote/super" --store "$branch_remote/store"
expect_success
branch_real=$(CDPATH= cd -- "$branch_remote" && pwd -P)
[ "$(grun -C "$branch_remote/super" config --local --get submodule.sub.url)" = \
  "$branch_real/group/foo" ]
[ "$(grun -C "$branch_remote/super/sub" rev-parse HEAD)" = "$branch_sha" ]

# Nested local remotes resolve relative URLs against the original parent source.
local_recursive="$tmp/local-recursive"
new_repo "$local_recursive/group/bar"
commit_file "$local_recursive/group/bar" f inner inner
local_bar_sha=$(gsetup -C "$local_recursive/group/bar" rev-parse HEAD)
new_repo "$local_recursive/group/foo"
commit_file "$local_recursive/group/foo" f outer outer
write_file "$local_recursive/group/foo/.gitmodules" '[submodule "inner"]
	path = inner
	url = ../bar'
gsetup -C "$local_recursive/group/foo" update-index --add \
  --cacheinfo "160000,$local_bar_sha,inner"
gsetup -C "$local_recursive/group/foo" add .gitmodules
gsetup -C "$local_recursive/group/foo" commit -qm inner
local_foo_sha=$(gsetup -C "$local_recursive/group/foo" rev-parse HEAD)
new_repo "$local_recursive/super"
commit_file "$local_recursive/super" README.md top super
gsetup -C "$local_recursive/super" remote add origin ../group/super-origin.git
write_file "$local_recursive/super/.gitmodules" '[submodule "sub"]
	path = sub
	url = ../foo'
gsetup -C "$local_recursive/super" update-index --add \
  --cacheinfo "160000,$local_foo_sha,sub"
gsetup -C "$local_recursive/super" add .gitmodules
gsetup -C "$local_recursive/super" commit -qm submodule
local_recursive_store="$local_recursive/store"
run_sextant "$local_recursive/super" --store "$local_recursive_store"
expect_success
local_recursive_real=$(CDPATH= cd -- "$local_recursive" && pwd -P)
[ "$(grun -C "$local_recursive/super" config --local --get submodule.sub.url)" = \
  "$local_recursive_real/group/foo" ]
[ "$(grun -C "$local_recursive/super/sub" config --local --get \
  submodule.inner.url)" = "$local_recursive_real/group/bar" ]
[ "$(grun -C "$local_recursive/super/sub" rev-parse HEAD)" = "$local_foo_sha" ]
[ "$(grun -C "$local_recursive/super/sub/inner" rev-parse HEAD)" = \
  "$local_bar_sha" ]
[ -z "$(find "$local_recursive_store" -mindepth 1 -print)" ]

# Network remotes are cached by their resolved URL.
net_basic="$tmp/net-basic"
new_repo "$tmp/remotes/netbasic"
commit_file "$tmp/remotes/netbasic" f one first
netbasic_sha=$(gsetup -C "$tmp/remotes/netbasic" rev-parse HEAD)
make_super "$net_basic/super" ../netbasic "$netbasic_sha"
gsetup -C "$net_basic/super" remote add origin https://git.example/super.git
net_basic_store="$net_basic/store"
run_sextant "$net_basic/super" --store "$net_basic_store"
expect_success
netbasic_key=$(cache_key https://git.example/netbasic)
net_basic_real=$(CDPATH= cd -- "$net_basic" && pwd -P)
net_basic_cache="$net_basic_real/store/$netbasic_key.git"
[ "$(grun -C "$net_basic/super" config --local --get submodule.sub.url)" = \
  "$net_basic_cache" ]
[ "$(grun --git-dir="$net_basic_cache" rev-parse --is-bare-repository)" = true ]
grun --git-dir="$net_basic_cache" cat-file -e "$netbasic_sha^{commit}"
[ "$(grun --git-dir="$net_basic_cache" rev-parse --verify \
  "refs/heads/sextant/commits/$netbasic_sha")" = "$netbasic_sha" ]
[ "$(grun -C "$net_basic/super/sub" rev-parse HEAD)" = "$netbasic_sha" ]

run_sextant "$net_basic/super" "--store=$net_basic_store"
expect_success

# A cached network commit works offline after the source and checkout disappear.
rm -rf "$tmp/remotes/netbasic"
remove_submodule "$net_basic/super"
run_sextant "$net_basic/super" --store "$net_basic_store"
expect_success
[ "$(grun -C "$net_basic/super" config --local --get submodule.sub.url)" = \
  "$net_basic_cache" ]
[ "$(grun -C "$net_basic/super/sub" rev-parse HEAD)" = "$netbasic_sha" ]

# Existing network caches fetch newly pinned commits and remain valid on failure.
net_update="$tmp/net-update"
new_repo "$tmp/remotes/netupdate"
commit_file "$tmp/remotes/netupdate" f one first
netu_first=$(gsetup -C "$tmp/remotes/netupdate" rev-parse HEAD)
make_super "$net_update/super" ../netupdate "$netu_first"
gsetup -C "$net_update/super" remote add origin https://git.example/super.git
net_update_store="$net_update/store"
run_sextant "$net_update/super" --store "$net_update_store"
expect_success
net_update_real=$(CDPATH= cd -- "$net_update" && pwd -P)
netu_cache="$net_update_real/store/$(cache_key https://git.example/netupdate).git"

commit_file "$tmp/remotes/netupdate" f two second
netu_second=$(gsetup -C "$tmp/remotes/netupdate" rev-parse HEAD)
commit_file "$tmp/remotes/netupdate" f three extra
gsetup -C "$net_update/super" update-index --cacheinfo \
  "160000,$netu_second,sub"
! grun --git-dir="$netu_cache" cat-file -e "$netu_second^{commit}" 2>/dev/null
run_sextant "$net_update/super" --store "$net_update_store"
expect_success
[ "$(grun -C "$net_update/super/sub" rev-parse HEAD)" = "$netu_second" ]
grun --git-dir="$netu_cache" cat-file -e "$netu_first^{commit}"
grun --git-dir="$netu_cache" cat-file -e "$netu_second^{commit}"
[ "$(grun --git-dir="$netu_cache" rev-parse --verify \
  "refs/heads/sextant/commits/$netu_second")" = "$netu_second" ]

# A failed network fetch leaves the valid cache and checkout untouched.
commit_file "$tmp/remotes/netupdate" f four fourth
netu_third=$(gsetup -C "$tmp/remotes/netupdate" rev-parse HEAD)
gsetup -C "$net_update/super" update-index --cacheinfo \
  "160000,$netu_third,sub"
mv "$tmp/remotes/netupdate" "$tmp/remotes/netupdate-gone"
run_sextant "$net_update/super" --store "$net_update_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: ' "$tmp/stderr"
[ "$(grun -C "$net_update/super/sub" rev-parse HEAD)" = "$netu_second" ]
grun --git-dir="$netu_cache" cat-file -e "$netu_second^{commit}"
! grun --git-dir="$netu_cache" cat-file -e "$netu_third^{commit}" 2>/dev/null
! grun --git-dir="$netu_cache" rev-parse --verify \
  "refs/heads/sextant/commits/$netu_third" >/dev/null 2>&1

# A missing network source with no cache fails without publishing a partial cache.
net_missing="$tmp/net-missing"
make_super "$net_missing/super" https://git.example/absent "$netbasic_sha"
net_missing_store="$net_missing/store"
run_sextant "$net_missing/super" --store "$net_missing_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: ' "$tmp/stderr"
[ ! -e "$net_missing/super/sub" ]
! grun -C "$net_missing/super" config --local --get submodule.sub.url \
  >/dev/null 2>&1
[ -z "$(find "$net_missing_store" -mindepth 1 -maxdepth 1 \
  ! -name '*.lock' -print)" ]

# A fetched network source without the pinned commit fails cleanly.
net_absent="$tmp/net-absent-commit"
new_repo "$tmp/remotes/netabsent"
commit_file "$tmp/remotes/netabsent" f one first
make_super "$net_absent/super" https://git.example/netabsent \
  1111111111111111111111111111111111111111
net_absent_store="$net_absent/store"
run_sextant "$net_absent/super" --store "$net_absent_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: submodule commit 1111111111111111111111111111111111111111 not found' \
  "$tmp/stderr"
[ ! -e "$net_absent/super/sub" ]
[ -z "$(find "$net_absent_store" -mindepth 1 -maxdepth 1 \
  ! -name '*.lock' -print)" ]

# A direct fetch that reports success without fetching falls back to refs.
net_fallback="$tmp/net-fallback"
new_repo "$tmp/remotes/netfallback"
commit_file "$tmp/remotes/netfallback" f one first
netf_first=$(gsetup -C "$tmp/remotes/netfallback" rev-parse HEAD)
make_super "$net_fallback/super" https://git.example/netfallback "$netf_first"
run_sextant "$net_fallback/super" --store "$net_fallback/store"
expect_success
commit_file "$tmp/remotes/netfallback" f two second
netf_second=$(gsetup -C "$tmp/remotes/netfallback" rev-parse HEAD)
gsetup -C "$net_fallback/super" update-index --cacheinfo \
  "160000,$netf_second,sub"
mkdir -p "$net_fallback/bin"
real_git=$(command -v git)
{
  printf '#!/bin/sh\n'
  printf 'for arg in "$@"; do\n'
  printf '  case "$arg" in\n'
  printf '    *":refs/heads/sextant/commits/"*) exit 0 ;;\n'
  printf '  esac\n'
  printf 'done\n'
  printf 'exec "%s" "$@"\n' "$real_git"
} >"$net_fallback/bin/git"
chmod +x "$net_fallback/bin/git"
set +e
(
  cd "$net_fallback/super"
  PATH="$net_fallback/bin:$PATH" GIT_CONFIG_GLOBAL=$run_config \
    GIT_CONFIG_NOSYSTEM=1 HOME="$tmp/home" \
    "$binary" submodules --store "$net_fallback/store"
) >"$tmp/stdout" 2>"$tmp/stderr"
fallback_status=$?
set -e
if [ "$fallback_status" -ne 0 ]; then
  cat "$tmp/stderr" >&2
  exit 1
fi
[ "$(grun -C "$net_fallback/super/sub" rev-parse HEAD)" = "$netf_second" ]

# A non-directory path at the network cache key is rejected.
net_notdir="$tmp/net-cache-not-directory"
make_super "$net_notdir/super" https://git.example/notdir \
  1111111111111111111111111111111111111111
net_notdir_store="$net_notdir/store"
mkdir -p "$net_notdir_store"
: >"$net_notdir_store/$(cache_key https://git.example/notdir).git"
run_sextant "$net_notdir/super" --store "$net_notdir_store"
[ "$status" -eq 1 ]
[ ! -s "$tmp/stdout" ]
grep -q '^sextant: cache path is not a directory: ' "$tmp/stderr"
[ ! -e "$net_notdir/super/sub" ]

# An already-initialized network submodule fetches missing commits from cache.
net_pre="$tmp/net-preinitialized"
new_repo "$tmp/remotes/netpre"
commit_file "$tmp/remotes/netpre" f one first
netpre_sha=$(gsetup -C "$tmp/remotes/netpre" rev-parse HEAD)
make_super "$net_pre/super-one" ../netpre "$netpre_sha"
gsetup -C "$net_pre/super-one" remote add origin https://git.example/super.git
make_super "$net_pre/super-two" ../netpre "$netpre_sha"
gsetup -C "$net_pre/super-two" remote add origin https://git.example/super.git
gsetup -C "$net_pre/super-one" submodule update --init -- sub \
  >/dev/null 2>&1
gsetup -C "$net_pre/super-one/sub" remote set-url origin \
  https://git.example/netpre
[ "$(grun -C "$net_pre/super-one/sub" config --get remote.origin.url)" = \
  https://git.example/netpre ]

commit_file "$tmp/remotes/netpre" f two second
netpre_next=$(gsetup -C "$tmp/remotes/netpre" rev-parse HEAD)
gsetup -C "$net_pre/super-two" update-index --cacheinfo \
  "160000,$netpre_next,sub"
run_sextant "$net_pre/super-two" --store "$net_pre/store"
expect_success
rm -rf "$tmp/remotes/netpre"
gsetup -C "$net_pre/super-one" update-index --cacheinfo \
  "160000,$netpre_next,sub"
run_sextant "$net_pre/super-one" --store "$net_pre/store"
expect_success
[ "$(grun -C "$net_pre/super-one/sub" rev-parse HEAD)" = "$netpre_next" ]
[ "$(grun -C "$net_pre/super-one/sub" config --get remote.origin.url)" = \
  https://git.example/netpre ]

# Nested network submodules use the cache and resolve relative URLs correctly.
net_recursive="$tmp/net-recursive"
new_repo "$tmp/remotes/netbar"
commit_file "$tmp/remotes/netbar" f inner inner
net_bar_sha=$(gsetup -C "$tmp/remotes/netbar" rev-parse HEAD)
new_repo "$tmp/remotes/netfoo"
commit_file "$tmp/remotes/netfoo" f outer outer
write_file "$tmp/remotes/netfoo/.gitmodules" '[submodule "inner"]
	path = inner
	url = ../netbar'
gsetup -C "$tmp/remotes/netfoo" update-index --add \
  --cacheinfo "160000,$net_bar_sha,inner"
gsetup -C "$tmp/remotes/netfoo" add .gitmodules
gsetup -C "$tmp/remotes/netfoo" commit -qm inner
net_foo_sha=$(gsetup -C "$tmp/remotes/netfoo" rev-parse HEAD)
make_super "$net_recursive/super" ../netfoo "$net_foo_sha"
gsetup -C "$net_recursive/super" remote add origin https://git.example/super.git
run_sextant "$net_recursive/super" --store "$net_recursive/store"
expect_success
net_recursive_real=$(CDPATH= cd -- "$net_recursive" && pwd -P)
net_foo_cache="$net_recursive_real/store/$(cache_key https://git.example/netfoo).git"
net_bar_cache="$net_recursive_real/store/$(cache_key https://git.example/netbar).git"
[ "$(grun -C "$net_recursive/super" config --local --get submodule.sub.url)" = \
  "$net_foo_cache" ]
[ "$(grun -C "$net_recursive/super/sub" config --local --get \
  submodule.inner.url)" = "$net_bar_cache" ]
[ "$(grun -C "$net_recursive/super/sub" rev-parse HEAD)" = "$net_foo_sha" ]
[ "$(grun -C "$net_recursive/super/sub/inner" rev-parse HEAD)" = \
  "$net_bar_sha" ]

# Nested network caches work offline after source and checkout removal.
rm -rf "$tmp/remotes/netfoo" "$tmp/remotes/netbar"
rm -rf "$net_recursive/super/sub" "$net_recursive/super/.git/modules/sub"
grun -C "$net_recursive/super" config --remove-section submodule.sub
run_sextant "$net_recursive/super" --store "$net_recursive/store"
expect_success
[ "$(grun -C "$net_recursive/super/sub" rev-parse HEAD)" = "$net_foo_sha" ]
[ "$(grun -C "$net_recursive/super/sub/inner" rev-parse HEAD)" = \
  "$net_bar_sha" ]

# Concurrent network runs serialize cache clones through the per-entry lock.
locking="$tmp/net-locking"
new_repo "$tmp/remotes/netlock"
commit_file "$tmp/remotes/netlock" f one first
lock_sha=$(gsetup -C "$tmp/remotes/netlock" rev-parse HEAD)
for name in one two; do
  make_super "$locking/$name" ../netlock "$lock_sha"
  gsetup -C "$locking/$name" remote add origin https://git.example/super.git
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
locking_real=$(CDPATH= cd -- "$locking" && pwd -P)
lock_cache="$locking_real/store/$(cache_key https://git.example/netlock).git"
one_cache=$(grun -C "$locking/one" config --local --get submodule.sub.url)
two_cache=$(grun -C "$locking/two" config --local --get submodule.sub.url)
[ "$one_cache" = "$lock_cache" ]
[ "$two_cache" = "$lock_cache" ]
[ "$(grun -C "$locking/one/sub" rev-parse HEAD)" = "$lock_sha" ]
[ "$(grun -C "$locking/two/sub" rev-parse HEAD)" = "$lock_sha" ]
