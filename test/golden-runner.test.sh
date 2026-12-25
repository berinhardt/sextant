#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
runner="$root/scripts/golden-runner.sh"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/sextant-runner-test-XXXXXX")
cleanup() {
  rm -rf "$tmp"
}
trap cleanup 0
trap 'cleanup; exit 1' HUP INT TERM

cases="$tmp/cases"
case_dir="$cases/works"
mkdir -p "$case_dir/repo" "$case_dir/expected"
printf '# fixture\n' >"$case_dir/repo/README.md"
printf '0\n' >"$case_dir/expected/exit-code"
printf 'hello\n' >"$case_dir/expected/stdout"
: >"$case_dir/expected/stderr"

output=$(sh "$runner" --cases "$cases" sh -c 'printf "hello\n"')
[ "$output" = "ok works
golden: 1 passed, 0 failed" ]

matrix_cases="$tmp/matrix-cases"
matrix_case="$matrix_cases/matrix-values"
mkdir -p "$matrix_case/repo" "$matrix_case/expected"
printf '# fixture\n' >"$matrix_case/repo/README.md"
printf '0\n' >"$matrix_case/expected/exit-code"
printf 'matrix=["a,b","c"]\n' >"$matrix_case/expected/stdout"
: >"$matrix_case/expected/stderr"
output=$(sh "$runner" --cases "$matrix_cases" sh -c \
  'printf "matrix=[\"c\",\"a,b\"]\n"')
[ "$output" = "ok matrix-values
golden: 1 passed, 0 failed" ]

set +e
output=$(sh "$runner" --cases "$cases" sh -c 'printf hello' 2>"$tmp/newline")
status=$?
set -e
[ "$status" -eq 1 ]
[ "$output" = "golden: 0 passed, 1 failed" ]
grep -q '^FAIL works$' "$tmp/newline"
grep -q '^  stdout differs:$' "$tmp/newline"

set +e
output=$(sh "$runner" --cases "$cases" sh -c 'printf "nope\n" >&2; exit 3' 2>"$tmp/failure")
status=$?
set -e
[ "$status" -eq 1 ]
[ "$output" = "golden: 0 passed, 1 failed" ]
grep -q '^FAIL works$' "$tmp/failure"
grep -q 'exitCode: expected 0, got 3' "$tmp/failure"
grep -q '^  stderr differs:$' "$tmp/failure"

set +e
sh "$runner" --cases "$cases" >/dev/null 2>"$tmp/usage"
status=$?
set -e
[ "$status" -eq 2 ]
grep -q '^missing command$' "$tmp/usage"
grep -q '^Usage: golden-runner.sh' "$tmp/usage"

set +e
sh "$runner" --bogus >/dev/null 2>"$tmp/option"
status=$?
set -e
[ "$status" -eq 2 ]
grep -q '^unknown option: --bogus$' "$tmp/option"

output=$(sh "$runner" --help)
[ "$output" = "Usage: golden-runner.sh [--cases <dir>] <command> [args...]" ]
