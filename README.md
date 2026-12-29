# sextant

Single-file C++20 CI helper for a CI `detect` job. Its
`sextant plan` command discovers subprojects, determines the maximum CI tier
from the triggering event, routes changed paths piped on stdin for pull
requests, and writes the `matrix`, `level`, and `has_work` step outputs to
`GITHUB_OUTPUT`. Its `sextant submodules` command initializes submodules
recursively from a shared bare-repository cache.

The implementation lives in `src/sextant.cpp` and builds to
`build/sextant`.

## Requirements

- C++20 compiler on a POSIX system (uses `fork` and `flock`)
- doctest (`doctest-dev`) for the C++ test suite
- `git` available on `PATH`
- `sha256sum` (coreutils) for the submodule cache integration test
- `gcovr` and GCC `gcov` for the coverage gate

## Build and usage

```sh
sh scripts/build-cpp.sh

git diff --name-only <base>...<head> | \
EVENT_NAME=pull_request \
PR_BASE_REF=develop \
GITHUB_OUTPUT=/tmp/ci-output \
build/sextant plan
```

`scripts/build-cpp.sh` and `scripts/test-cpp.sh` use `${CXX:-c++}`; set `CXX`
to compile with a different compiler.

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
      build/sextant plan
```

`GITHUB_OUTPUT` is required; the binary appends:

```text
matrix=["Catalyst","SDL3MCP","sloop"]
level=3
has_work=true
```

`matrix` is the JSON array consumed by downstream tier loops, `level` is the
maximum tier to run, and `has_work` is `false` only when routing selects no
subprojects (for example a lib-only diff). On success, `sextant plan` also
prints a summary line to stdout:

```text
sextant: event=<event> level=<level> matrix=<matrix>
```

Running `sextant` with no command, an unknown command, or invalid arguments
prints usage to stderr and exits nonzero. `sextant --help` prints usage to
stdout and exits zero.

### Submodule cache

```sh
build/sextant submodules [--store <dir>]
```

`--store` (also accepted as `--store=<dir>`) defaults to `/git-cache`. The
command initializes every submodule recorded in the superproject index, then
processes nested submodules recursively. It is silent on success and exits
nonzero on failure.

For each submodule it:

- resolves the source URL from `.gitmodules`; relative URLs are resolved
  against the default remote of the owning superproject, or against the
  original parent source URL for nested submodules.
- **Local remotes** (`file://` URLs and local filesystem paths) are served
  directly. The owning superproject's local `submodule.<name>.url` is set to
  the resolved local source and `git submodule update --init` is run with
  `protocol.file.allow=always`. No cache entry, lock, or pin is created.
  Local relative paths are converted to absolute paths so nested submodules
  keep resolving against the original parent source.
- **Network remotes** are cached:
  - the cache is keyed by the SHA-256 of the resolved URL and uses
    `<store>/<sha256>.git` as a bare repository, with a sibling
    `<store>/<sha256>.lock` file. An exclusive `flock` on that file covers the
    cache check, clone or fetch, and submodule initialization.
  - the cache is reused without network access when it already contains the
    recorded gitlink commit. Otherwise it clones or fetches from the source
    URL. New caches are built in a temporary directory and renamed into place.
  - every requested commit is pinned at
    `refs/heads/sextant/commits/<sha>` inside the bare cache so cache GC
    retains it.
  - the owning superproject's local `submodule.<name>.url` is set to the
    absolute cache path and `git submodule update --init` runs for that path.
    For an already-initialized submodule, a missing commit is fetched from the
    cache first and the checkout uses `--no-fetch`, so its existing remote is
    left unchanged and is not contacted.

Neither local nor network processing evicts or prunes the cache.

## Behaviour

### Subproject discovery

A top-level directory `<name>` is a subproject when
`./<name>/test/tier1.sh` exists as a file. The job fails if none are found.

### Maximum tier

The ordered tiers are:

1. static analyzers + formatting
2. pure unit tests
3. integration tests
4. end-to-end tests + smoke tests + automated runs

| Event | Level |
| --- | --- |
| `pull_request` to `develop`, `master`, or `stable` | 3 |
| `pull_request` to any other base | 2 |
| `release` published | 4 |
| `workflow_dispatch` | `INPUT_LEVEL`, default `4`, validated as 1–4 |

Unsupported events and invalid dispatch levels fail the job.

### Change routing

- Non-PR events select all subprojects and ignore stdin.
- For pull requests, newline-separated changed paths are read from stdin
  (CRLF line endings and blank lines are tolerated).
- **Input contract:** the stdin paths must be sorted by path, as produced by
  `git diff --name-only`. Routing relies on sorted groups to skip already
  accepted subprojects without duplicate checks.
- Empty stdin selects all subprojects.
- Subproject discovery is lazy: project directories are scanned when all
  subprojects are needed, or to validate that at least one exists when a PR
  diff selects none (for example a lib-only diff). Normal PR routing only
  checks `./<candidate>/test/tier1.sh` for changed candidates.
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

## Agent skill

`skills/use-sextant/` contains a user-invoked agent skill that audits a
repository, maps its tests onto the four tiers, offers tier-1 static tooling,
writes per-subproject `test/tier1.sh` … `test/tier4.sh` scripts, and scaffolds
Gitea validation workflows.

Install it by copying or symlinking the directory into the skill directory of
the agent that will use it, for example:

```sh
cp -R skills/use-sextant ~/.config/opencode/skills/use-sextant
```

## Tests

```sh
sh scripts/test.sh
```

`sh scripts/test.sh` builds `sextant`, runs the doctest suite in
`test/sextant-doctest.cpp`, runs every golden input → output case against
`sextant plan`, checks the golden runner CLI, runs the CLI and submodule cache
integration tests, and then runs the coverage gate.

`sh scripts/test-cpp-coverage.sh` builds one coverage-instrumented test
binary, runs the doctest, golden, CLI, and submodule integration suites against
it, and enforces coverage for `src/sextant.cpp` via `gcovr`. The coverage
builds use `g++` (override with `COVERAGE_CXX`) so `gcovr` can read the
coverage data. Compiler-generated throw and non-code branches and untestable
OS-failure paths are excluded. The script also enforces 100% function coverage
so it remains compatible with older `gcovr` releases. It can be run on its own:

```sh
sh scripts/test-cpp-coverage.sh
```

`sh scripts/test-cpp.sh` builds and runs only the doctest suite.

Each golden case lives in `test/golden/cases/<case-name>/`:

- `repo/` — fixture working tree copied for the run
- `env` — optional `KEY=VALUE` environment overrides
- `stdin` — optional stdin input
- `no-output` — optional marker to leave `GITHUB_OUTPUT` unset
- `expected/exit-code`, `expected/stdout`, `expected/stderr`
- `expected/outputs` — optional; absent means no output file should be written

Run the golden set against any command (executed with the fixture repo as its
working directory):

```sh
sh scripts/build-cpp.sh
sh scripts/golden-runner.sh [--cases <dir>] <command> [args...]
# e.g.
sh scripts/golden-runner.sh build/sextant plan
```

The runner prints one `ok`/`FAIL` line per case and exits nonzero if any case
differs from its golden expected result. Matrix array elements are normalized
before comparison so discovery order does not affect results.

## CI and releases

Gitea Actions runs `sh scripts/test.sh` for every pull request via
`.gitea/workflows/pull-request.yml`.

Publishing a release runs the same tests, builds the binary with
`scripts/build-cpp.sh`, and attaches these assets to the release via
`.gitea/workflows/release.yml`:

- `sextant-linux-amd64`
- `sextant-linux-amd64.sha256`
