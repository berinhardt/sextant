# sextant

Zero-dependency change router for the HomeLab CI `detect` job, implemented in
Node.js (`bin/sextant-detect.js`), Python (`bin/sextant-detect.py`), and C++
(`src/sextant-detect.cpp`).

It discovers subprojects, determines the maximum CI tier from the triggering
event, routes a pull request diff to the affected subprojects, and writes the
`matrix`, `level`, and `has_work` step outputs to `GITHUB_OUTPUT`. All
implementations pass the same golden suite.

## Requirements

- Node.js 20+
- Python 3.9+ (for the Python implementation)
- C++20 compiler (for the C++ implementation)
- `git` available on `PATH`

## Usage

The job must first check out the repository with the PR head available (step 1
of the existing `detect` job), then run the script from the repository root:

```yaml
- name: Discover subprojects and route changes
  shell: bash
  env:
    EVENT_NAME: ${{ gitea.event_name }}
    PR_BASE_REF: ${{ gitea.base_ref }}
    PR_BASE_SHA: ${{ gitea.event.pull_request.base.sha }}
    PR_HEAD_SHA: ${{ gitea.event.pull_request.head.sha }}
    INPUT_LEVEL: ${{ inputs.level }}
  run: node /path/to/sextant/bin/sextant-detect.js
```

or directly:

```sh
EVENT_NAME=pull_request \
PR_BASE_REF=develop \
PR_BASE_SHA=<base-sha> \
PR_HEAD_SHA=<head-sha> \
GITHUB_OUTPUT=/tmp/ci-output \
node bin/sextant-detect.js

# Python equivalent
python3 bin/sextant-detect.py

# C++ equivalent
npm run build:cpp
build/sextant-detect
```

`GITHUB_OUTPUT` is required; the script appends:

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

## Tests

```sh
npm test
npm run check
```

`npm test` runs the golden input → output cases in `test/golden/cases.json`
and enforces 100% line, branch, and function coverage for `src/` and `bin/`.

Each golden case provides a fixture repository (`projects`, `extraFiles`,
`changes`, `originRefs`), environment variables (`$BASE` and `$HEAD` expand to
the fixture commit SHAs), and the exact expected process result (`exitCode`,
`stdout`, `stderr`, and `GITHUB_OUTPUT` values).

Run the golden set against any command (executed with the fixture repo as its
working directory):

```sh
npm run golden -- node "$PWD/bin/sextant-detect.js"
npm run golden:js
npm run golden:python
npm run golden:cpp
# or
node scripts/golden-runner.js [--cases <path>] <command> [args...]
```

The runner prints one `ok`/`FAIL` line per case and exits nonzero if any case
differs from its golden expected result.
