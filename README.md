# sextant

Zero-dependency C++ change router for the HomeLab CI `detect` job.

It discovers subprojects, determines the maximum CI tier from the triggering
event, routes a pull request diff to the affected subprojects, and writes the
`matrix`, `level`, and `has_work` step outputs to `GITHUB_OUTPUT`.

Four C++ implementations pass the same golden suite:

- `src/sextant-detect.cpp` → `build/sextant-detect`: runs the git CLI, collects
  the diff output, and parses it into a list of changed paths before routing.
- `src/sextant-detect-stream.cpp` → `build/sextant-detect-stream`: pipes the
  `git diff` output and processes it one line at a time, skipping lines that
  start with already-accepted subprojects.
- `src/sextant-detect-libgit2.cpp` → `build/sextant-detect-libgit2`: uses
  libgit2 in-process to materialize the changed path list before routing.
- `src/sextant-detect-libgit2-stream.cpp` →
  `build/sextant-detect-libgit2-stream`: uses libgit2 in-process and routes
  each delta path as it is visited, skipping already-accepted subprojects.

A measurement baseline (`src/sextant-baseline.cpp` →
`build/sextant-baseline`) only runs `git diff --name-only` for PR cases and
does not perform routing; use it with `scripts/benchmark.js` to measure the
fixed git/fixture cost.

## Requirements

- C++20 compiler (for the implementations)
- libgit2 development headers and `pkg-config` (`libgit2-dev`)
- Node.js 20+ (for the golden test harness and runner)
- `git` available on `PATH`

## Build and usage

```sh
npm run build:cpp

EVENT_NAME=pull_request \
PR_BASE_REF=develop \
PR_BASE_SHA=<base-sha> \
PR_HEAD_SHA=<head-sha> \
GITHUB_OUTPUT=/tmp/ci-output \
build/sextant-detect
```

The streamed variant is run the same way via `build/sextant-detect-stream`.

The job must first check out the repository with the PR head available (step 1
of the existing `detect` job), then run the binary from the repository root:

```yaml
- name: Discover subprojects and route changes
  shell: bash
  env:
    EVENT_NAME: ${{ gitea.event_name }}
    PR_BASE_REF: ${{ gitea.base_ref }}
    PR_BASE_SHA: ${{ gitea.event.pull_request.base.sha }}
    PR_HEAD_SHA: ${{ gitea.event.pull_request.head.sha }}
    INPUT_LEVEL: ${{ inputs.level }}
  run: |
    npm run build:cpp
    build/sextant-detect
```

`GITHUB_OUTPUT` is required; the binary appends:

```text
matrix=["Catalyst","SDL3MCP","sloop"]
level=3
has_work=true
```

`matrix` is the JSON array consumed by downstream tier loops, `level` is the
maximum tier to run, and `has_work` is `false` only when routing selects no
subprojects (for example a lib-only diff).

## Behaviour

### Subproject discovery

A top-level directory `<name>` is a subproject when
`./<name>/test/tier1.sh` exists as a file. The job fails if none are found.

### Maximum tier

| Event | Level |
| --- | --- |
| `pull_request` to `develop` | 3 |
| `pull_request` to `master` | 4 |
| `pull_request` to any other base | 2 |
| `release` published | 5 |
| `workflow_dispatch` | `INPUT_LEVEL`, default `5`, validated as 1–5 |

Unsupported events and invalid dispatch levels fail the job.

### Change routing

- Non-PR events select all subprojects.
- For pull requests, changed files are computed with `git diff --name-only
  <base>...<head>`, falling back to a two-dot diff and then to
  `origin/<base_ref>` when the base SHA is missing or all zeros.
- A missing or empty diff selects all subprojects.
- For each changed path, its first directory is the candidate subproject:
  - `lib/...` is skipped.
  - If `<candidate>/test/tier1.sh` does not exist (including root-level files
    and paths such as `docs/guide.md`), the script warns and selects all
    subprojects.
  - Otherwise the candidate is added to the selection.
- A lib-only diff produces `matrix=[]` and `has_work=false`.

The streamed variant processes the diff incrementally as git writes it and
skips subsequent lines whose path starts with `<accepted>/` for an already
accepted subproject.

## Tests

```sh
npm test
npm run check
```

`npm test` builds all C++ variants and runs every golden input → output case
in `test/golden/cases.json` against each one.

Each golden case provides a fixture repository (`projects`, `extraFiles`,
`changes`, `originRefs`), environment variables (`$BASE` and `$HEAD` expand to
the fixture commit SHAs), and the exact expected process result (`exitCode`,
`stdout`, `stderr`, and `GITHUB_OUTPUT` values).

Run the golden set against any command (executed with the fixture repo as its
working directory):

```sh
npm run golden -- build/sextant-detect
npm run golden:cpp
npm run golden:cpp-stream
npm run golden:cpp-libgit2
npm run golden:cpp-libgit2-stream
# or
node scripts/golden-runner.js [--cases <path>] <command> [args...]
```

The runner prints one `ok`/`FAIL` line per case and exits nonzero if any case
differs from its golden expected result.

To benchmark commands over the same fixtures without comparing outputs:

```sh
npm run benchmark -- build/sextant-detect
npm run benchmark -- build/sextant-detect-stream
npm run benchmark -- build/sextant-detect-libgit2
npm run benchmark -- build/sextant-detect-libgit2-stream
npm run benchmark -- build/sextant-baseline
```
