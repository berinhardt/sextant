#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
binary=${SEXTANT_BIN:-"$root/build/sextant"}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/sextant-cli-test-XXXXXX")
cleanup() {
  rm -rf "$tmp"
}
trap cleanup 0
trap 'cleanup; exit 1' HUP INT TERM

repo="$tmp/repo"
mkdir -p "$repo/Catalyst/test"
printf '#!/bin/sh\n' >"$repo/Catalyst/test/tier1.sh"
output="$tmp/github-output"
stdout="$tmp/stdout"
stderr="$tmp/stderr"
expected="$tmp/expected"

usage="$tmp/usage"
printf '%s\n' \
  'Usage: sextant <command>' \
  '' \
  'Commands:' \
  '  plan         Determine CI tier and selected subprojects' \
  '  submodules   Cache and initialize submodules' >"$usage"

run_cli() {
  rm -f "$output"
  set +e
  (
    cd "$repo"
    unset EVENT_NAME PR_BASE_REF INPUT_LEVEL GITHUB_OUTPUT
    EVENT_NAME=release
    GITHUB_OUTPUT=$output
    export EVENT_NAME GITHUB_OUTPUT
    exec "$binary" "$@"
  ) >"$stdout" 2>"$stderr"
  status=$?
  set -e
}

run_cli plan
[ "$status" -eq 0 ]
printf '%s\n' 'sextant: event=release level=4 matrix=["Catalyst"]' >"$expected"
cmp -s "$stdout" "$expected"
[ ! -s "$stderr" ]
printf '%s\n' \
  'matrix=["Catalyst"]' \
  'level=4' \
  'has_work=true' >"$expected"
cmp -s "$output" "$expected"

run_cli
[ "$status" -eq 1 ]
[ ! -s "$stdout" ]
cmp -s "$stderr" "$usage"
[ ! -e "$output" ]

run_cli --help
[ "$status" -eq 0 ]
cmp -s "$stdout" "$usage"
[ ! -s "$stderr" ]
[ ! -e "$output" ]

run_cli bogus
[ "$status" -eq 1 ]
[ ! -s "$stdout" ]
{
  printf '%s\n' 'sextant: unknown command: bogus'
  cat "$usage"
} >"$expected"
cmp -s "$stderr" "$expected"
[ ! -e "$output" ]

run_cli plan extra
[ "$status" -eq 1 ]
[ ! -s "$stdout" ]
{
  printf '%s\n' 'sextant: unexpected argument for plan: extra'
  cat "$usage"
} >"$expected"
cmp -s "$stderr" "$expected"
[ ! -e "$output" ]

run_cli submodules --store
[ "$status" -eq 1 ]
[ ! -s "$stdout" ]
{
  printf '%s\n' 'sextant: --store requires a path'
  cat "$usage"
} >"$expected"
cmp -s "$stderr" "$expected"
[ ! -e "$output" ]

run_cli submodules --store=
[ "$status" -eq 1 ]
[ ! -s "$stdout" ]
{
  printf '%s\n' 'sextant: --store requires a non-empty path'
  cat "$usage"
} >"$expected"
cmp -s "$stderr" "$expected"
[ ! -e "$output" ]
