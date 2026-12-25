# sextant

Zero-dependency C++ change router for the HomeLab CI `detect` job.

It discovers subprojects, determines the maximum CI tier from the triggering
event, routes changed paths piped on stdin for pull requests, and writes the
`matrix`, `level`, and `has_work` step outputs to `GITHUB_OUTPUT`.

The implementation lives in `src/sextant-detect.cpp` and builds to
`build/sextant-detect`.

## Requirements

- C++20 compiler
- Node.js 20+ (for the golden test harness and runner)
- doctest and gcovr (`doctest-dev`, `gcovr`) for the C++ test suite
- `git` available on `PATH`

## Build and usage

```sh
sh scripts/build-cpp.sh

git diff --name-only <base>...<head> | \
EVENT_NAME=pull_request \
PR_BASE_REF=develop \
GITHUB_OUTPUT=/tmp/ci-output \
build/sextant-detect
```

The job must first check out the repository with the PR head available (step 1
of the existing `detect` job), then pipe the changed paths from git:

```yaml
- name: Discover subprojects and route changes
  shell: bash
  env:
    EVENT_NAME: ${{ gitea.event_name }}
    PR_BASE_REF: ${{ gitea.base_ref }}
    INPUT_LEVEL: ${{ inputs.level }}
  run: |
    sh scripts/build-cpp.sh
    git diff --name-only "${{ gitea.event.pull_request.base.sha }}...${{ gitea.event.pull_request.head.sha }}" |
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

- Non-PR events select all subprojects and ignore stdin.
- For pull requests, newline-separated changed paths are read from stdin
  (CRLF line endings and blank lines are tolerated).
- **Input contract:** the stdin paths must be sorted by path, as produced by
  `git diff --name-only`. Routing relies on sorted groups to skip already
  accepted subprojects without duplicate checks.
- Empty stdin selects all subprojects.
- Subproject discovery is lazy: project directories are scanned only when all
  subprojects are needed. Normal PR routing only checks
  `./<candidate>/test/tier1.sh` for changed candidates.
- For each changed path, its first directory is the candidate subproject:
  - `lib/...` is skipped.
  - Repeated paths from the same accepted subproject are skipped.
  - If `<candidate>/test/tier1.sh` does not exist (including root-level files
    and paths such as `docs/guide.md`), the script warns and selects all
    subprojects.
  - Otherwise the candidate is added to the selection.
- PR targets preserve sorted diff order. Discovery order for select-all paths
  follows filesystem iteration order and is not guaranteed sorted. A lib-only
  diff produces `matrix=[]` and `has_work=false`.

## Tests

```sh
node --test
sh scripts/test-cpp-coverage.sh
```

`node --test` builds `sextant-detect`, runs every golden input → output case
in `test/golden/cases.json` against it, and runs the doctest coverage suite.

`sh scripts/test-cpp-coverage.sh` builds and runs the doctest suite in
`test/sextant-doctest.cpp` with GCC coverage instrumentation and enforces 100%
line, branch, and function coverage for `src/sextant-detect.cpp` via gcovr
(excluding compiler-generated throw/unreachable branches).

Each golden case provides a fixture directory (`projects`, `extraFiles`),
environment variables, `stdin` input, and the exact expected process result
(`exitCode`, `stdout`, `stderr`, and `GITHUB_OUTPUT` values).

Run the golden set against any command (executed with the fixture repo as its
working directory):

```sh
sh scripts/build-cpp.sh
node scripts/golden-runner.mjs [--cases <path>] <command> [args...]
# e.g.
node scripts/golden-runner.mjs build/sextant-detect
```

The runner prints one `ok`/`FAIL` line per case and exits nonzero if any case
differs from its golden expected result.

To benchmark a command over the same fixtures without comparing outputs:

```sh
node scripts/benchmark.mjs build/sextant-detect
```
