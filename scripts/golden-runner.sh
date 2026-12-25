#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
default_cases="$root/test/golden/cases"
invocation_cwd=$(pwd)

usage() {
  printf '%s\n' "Usage: golden-runner.sh [--cases <dir>] <command> [args...]"
}

die_usage() {
  printf '%s\n' "$1" >&2
  usage >&2
  exit 2
}

resolve_token() {
  token=$1
  case $token in
  */*) ;;
  *)
    printf '%s\n' "$token"
    return
    ;;
  esac
  case $token in
  /*)
    printf '%s\n' "$token"
    return
    ;;
  esac
  candidate="$invocation_cwd/$token"
  if [ -e "$candidate" ]; then
    printf '%s\n' "$candidate"
  else
    printf '%s\n' "$token"
  fi
}

normalize_matrix_file() {
  trailing_newline=0
  if [ -s "$1" ] && [ "$(tail -c 1 "$1" | wc -l)" -eq 1 ]; then
    trailing_newline=1
  fi
  LC_ALL=C awk '
    function trim(value) {
      sub(/^[ \t\r\n]+/, "", value)
      sub(/[ \t\r\n]+$/, "", value)
      return value
    }
    function array_end(text, start, length_, i, c, in_string, escaped) {
      in_string = 0
      escaped = 0
      for (i = start; i <= length_; i++) {
        c = substr(text, i, 1)
        if (in_string) {
          if (escaped) {
            escaped = 0
          } else if (c == "\\") {
            escaped = 1
          } else if (c == "\"") {
            in_string = 0
          }
        } else if (c == "\"") {
          in_string = 1
        } else if (c == "]") {
          return i
        }
      }
      return 0
    }
    function split_elements(inner, parts, length_, i, c, in_string, escaped, depth, n, current) {
      n = 0
      current = ""
      in_string = 0
      escaped = 0
      depth = 0
      length_ = length(inner)
      if (trim(inner) == "") {
        return 0
      }
      for (i = 1; i <= length_; i++) {
        c = substr(inner, i, 1)
        if (in_string) {
          current = current c
          if (escaped) {
            escaped = 0
          } else if (c == "\\") {
            escaped = 1
          } else if (c == "\"") {
            in_string = 0
          }
          continue
        }
        if (c == "\"") {
          in_string = 1
          current = current c
        } else if (c == "[" || c == "{") {
          depth++
          current = current c
        } else if (c == "]" || c == "}") {
          depth--
          if (depth < 0) {
            valid = 0
            return 0
          }
          current = current c
        } else if (c == "," && depth == 0) {
          current = trim(current)
          if (current == "") {
            valid = 0
            return 0
          }
          n++
          parts[n] = current
          current = ""
        } else {
          current = current c
        }
      }
      if (in_string || depth != 0) {
        valid = 0
        return 0
      }
      current = trim(current)
      if (current == "") {
        valid = 0
        return 0
      }
      n++
      parts[n] = current
      return n
    }
    function sort_values(inner, n, a, i, j, tmp, out) {
      valid = 1
      n = split_elements(inner, a)
      if (!valid) {
        return ""
      }
      for (i = 1; i <= n; i++) {
        for (j = i + 1; j <= n; j++) {
          if (a[j] < a[i]) {
            tmp = a[i]
            a[i] = a[j]
            a[j] = tmp
          }
        }
      }
      out = ""
      for (i = 1; i <= n; i++) {
        out = out (i > 1 ? "," : "") a[i]
      }
      return out
    }
    {
      line = $0
      out = ""
      while ((pos = index(line, "matrix=[")) > 0) {
        pre = substr(line, 1, pos - 1)
        rest = substr(line, pos + 8)
        end = array_end(rest, 1, length(rest))
        if (end == 0) {
          out = out line
          line = ""
          break
        }
        inner = substr(rest, 1, end - 1)
        token = substr(line, pos, 8 + end)
        valid = 1
        sorted = sort_values(inner)
        if (valid) {
          out = out pre "matrix=[" sorted "]"
        } else {
          out = out pre token
        }
        line = substr(line, pos + 8 + end)
      }
      print out line
    }
  ' "$1" >"$2"
  if [ "$trailing_newline" -eq 0 ] && [ -s "$2" ]; then
    printf '%s' "$(cat "$2")" >"$2"
  fi
}

tmp_parent=
cleanup() {
  if [ -n "$tmp_parent" ]; then
    rm -rf "$tmp_parent"
    tmp_parent=
  fi
}
trap cleanup 0
trap 'cleanup; exit 1' HUP INT TERM

cases_dir=$default_cases
while [ "$#" -gt 0 ]; do
  case $1 in
  -h|--help)
    usage
    exit 0
    ;;
  --cases)
    [ "$#" -ge 2 ] || die_usage "--cases requires a path"
    cases_dir=$2
    shift 2
    ;;
  --)
    shift
    break
    ;;
  -*)
    die_usage "unknown option: $1"
    ;;
  *)
    break
    ;;
  esac
done

[ "$#" -ge 1 ] || die_usage "missing command"
[ -d "$cases_dir" ] || die_usage "cases directory not found: $cases_dir"

resolved_command=$(resolve_token "$1")
shift
args_count=$#
arg_index=0
while [ "$arg_index" -lt "$args_count" ]; do
  token=$1
  shift
  resolved_arg=$(resolve_token "$token")
  set -- "$@" "$resolved_arg"
  arg_index=$((arg_index + 1))
done

total=0
failed=0

for case_dir in "$cases_dir"/*; do
  [ -d "$case_dir" ] || continue
  name=${case_dir##*/}
  total=$((total + 1))

  tmp_parent=$(mktemp -d "${TMPDIR:-/tmp}/sextant-golden-XXXXXX")
  fixture_root="$tmp_parent/repo"
  output_path="$tmp_parent/github-output"
  actual_stdout="$tmp_parent/stdout"
  actual_stderr="$tmp_parent/stderr"
  errors="$tmp_parent/errors"
  : >"$errors"
  mkdir "$fixture_root"
  (cd "$case_dir/repo" && cp -R . "$fixture_root/")

  if [ -f "$case_dir/stdin" ]; then
    stdin_path="$case_dir/stdin"
  else
    stdin_path=/dev/null
  fi

  if (
    unset EVENT_NAME PR_BASE_REF PR_BASE_SHA PR_HEAD_SHA INPUT_LEVEL GITHUB_OUTPUT
    if [ -f "$case_dir/env" ]; then
      while IFS='=' read -r key value || [ -n "$key" ]; do
        [ -n "$key" ] || continue
        export "$key=$value"
      done <"$case_dir/env"
    fi
    if [ -f "$case_dir/no-output" ]; then
      unset GITHUB_OUTPUT
    else
      GITHUB_OUTPUT=$output_path
      export GITHUB_OUTPUT
    fi
    cd "$fixture_root"
    exec "$resolved_command" "$@"
  ) <"$stdin_path" >"$actual_stdout" 2>"$actual_stderr"; then
    actual_exit=0
  else
    actual_exit=$?
  fi

  case_failed=0
  expected_exit=$(cat "$case_dir/expected/exit-code")
  if [ "$actual_exit" != "$expected_exit" ]; then
    printf '  exitCode: expected %s, got %s\n' \
      "$expected_exit" "$actual_exit" >>"$errors"
    case_failed=1
  fi

  normalize_matrix_file "$case_dir/expected/stdout" "$tmp_parent/expected-stdout"
  normalize_matrix_file "$actual_stdout" "$tmp_parent/actual-stdout"
  if ! cmp -s "$tmp_parent/expected-stdout" "$tmp_parent/actual-stdout"; then
    printf '  stdout differs:\n' >>"$errors"
    diff -u "$tmp_parent/expected-stdout" "$tmp_parent/actual-stdout" \
      >>"$errors" 2>&1 || true
    case_failed=1
  fi

  if ! cmp -s "$case_dir/expected/stderr" "$actual_stderr"; then
    printf '  stderr differs:\n' >>"$errors"
    diff -u "$case_dir/expected/stderr" "$actual_stderr" \
      >>"$errors" 2>&1 || true
    case_failed=1
  fi

  if [ -f "$case_dir/expected/outputs" ]; then
    if [ ! -f "$output_path" ]; then
      printf '  outputs: expected file, got <missing>\n' >>"$errors"
      case_failed=1
    else
      normalize_matrix_file "$case_dir/expected/outputs" "$tmp_parent/expected-outputs"
      normalize_matrix_file "$output_path" "$tmp_parent/actual-outputs"
      if ! cmp -s "$tmp_parent/expected-outputs" "$tmp_parent/actual-outputs"; then
        printf '  outputs differ:\n' >>"$errors"
        diff -u "$tmp_parent/expected-outputs" "$tmp_parent/actual-outputs" \
          >>"$errors" 2>&1 || true
        case_failed=1
      fi
    fi
  elif [ -e "$output_path" ]; then
    printf '  outputs: expected <missing>, got file\n' >>"$errors"
    case_failed=1
  fi

  if [ "$case_failed" -ne 0 ]; then
    failed=$((failed + 1))
    printf 'FAIL %s\n' "$name" >&2
    cat "$errors" >&2
  else
    printf 'ok %s\n' "$name"
  fi

  rm -rf "$tmp_parent"
  tmp_parent=
done

printf 'golden: %s passed, %s failed\n' "$((total - failed))" "$failed"
[ "$failed" -eq 0 ]
