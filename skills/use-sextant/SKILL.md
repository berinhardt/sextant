---
name: use-sextant
description: "Adopt Sextant CI tiers in a repository: detect subprojects, map tests to four tiers, choose tier-1 static tooling, write tier gate scripts, and scaffold Gitea workflows."
disable-model-invocation: true
---

# Use Sextant

Set up a repository for `sextant plan` and ordered per-subproject tier gates.

Sextant discovers a subproject `<name>` only when `./<name>/test/tier1.sh` exists. The tiers are:

1. Static analyzers + linters + formatters
2. Pure unit tests
3. Integration tests
4. End-to-end tests + smoke tests + automated runs

The routing contract is: every PR runs tiers 1–2; PRs to `develop`, `master`, or `stable` run 1–3; releases run 1–4; manual dispatch selects 1–4 with default 4. `lib/...` changes are ignored, and root-level or unknown paths select all subprojects.

This skill writes tier gate scripts and Gitea workflows only. Leave build systems, dependency manifests, and unrelated CI alone unless the user asks.

## 1. Explore

Read the repository instructions and existing CI, build/package manifests, test configuration, every test file/target/script, formatter/linter/analyzer configs, `.gitmodules`, and LFS usage (`.gitattributes`).

Finish with an exhaustive inventory where every test artifact belongs to a subproject and a tier, or is explicitly reported as unmapped/out of scope. Use [references/tiers.md](references/tiers.md) for the classification rules.

Detect subprojects as top-level directories that represent independent projects or packages, supported by evidence such as their own build manifest, tests, or deployable output. Keep vendored and shared directories out of the candidate list (`lib/`, `vendor/`, `third_party/`, `node_modules/`, `scripts/`, `docs/`).

If the repository is single-root with no valid top-level subprojects, stop and explain the limitation: Sextant routes changed paths by top-level subproject directory and requires `<name>/test/tier1.sh`. Do not invent wrapper subprojects or offer a fallback layout; tell the user to restructure into top-level project directories or use another CI scheme.

## 2. Offer tier-1 static tooling

Read [references/static-analysis.md](references/static-analysis.md). Prefer formatters, linters, and analyzers the repository already configures or runs in existing CI.

For each language present, offer a short menu of relevant tools. For each candidate name:

- whether the tool is already configured or needs a new config
- whether it is already installed or how CI will provide it
- which first-party files it covers, excluding vendored/build/generated trees
- the check-only command for CI

Let the user choose, defaulting to existing configured tools. Report missing prerequisites instead of installing dependencies silently.

## 3. Confirm the plan

Present one compact table per subproject covering the subproject directory, chosen tier-1 tooling, and the tier 2/3/4 tests. List empty tiers and any unclassified tests. Write files only after the user confirms the subprojects, tier mapping, and tool choices.

## 4. Write the tier gate scripts

For each confirmed subproject create executable `test/tier1.sh` … `test/tier4.sh` (mode 755). Start from [templates/tier.sh](templates/tier.sh). Merge into existing tier scripts where present, preserving existing working commands.

Each gate must:

- work from any current directory by resolving `repo_root` from the script path
- exit nonzero with a clear `<subproject>/tier<N>:` failure message
- run check-only formatting, lint, and static-analysis commands in tier 1
- match the tier rules in [references/tiers.md](references/tiers.md)
- for an empty tier, print `<subproject>/tier<N>: no tests in this tier yet` and exit 0

For projects with a build directory, use the HomeLab gate shape: define `<PROJECT>_CI_BUILD_DIR` defaulting to `build/ci-<project>`, and when the value is relative prepend `repo_root`, leaving absolute paths untouched. That keeps local and CI build trees aligned while allowing an environment override for caches or out-of-tree builds. Omit the build-directory lines for ecosystems that do not use one.

Every tier job in CI gets a fresh checkout, so each script must configure and build whatever that tier needs rather than relying on artifacts from an earlier tier job.

## 5. Write the Gitea workflows

Create or update:

- `.gitea/workflows/validation.yml` from [templates/validation.yml](templates/validation.yml)
- `.gitea/workflows/subproject.yml` from [templates/subproject.yml](templates/subproject.yml)

Adapt the templates to the target repository:

- reuse the repository's existing pinned `actions/checkout` SHA when one exists; otherwise keep the template pin
- keep `lfs: true` only when the repository tracks LFS files
- keep the `sextant submodules` step only when `.gitmodules` exists
- preserve unrelated jobs and existing workflow content
- keep `workflow_dispatch` accepting levels 1–4 with default 4

The generated `gate` job prints `ccache --show-stats` when `ccache` is available and skips with a stderr note otherwise. The workflow assumes `sextant` is available on the runner `PATH`. Report those runner prerequisites if the repository does not already provision them.

## 6. Verify and report

- run `sh -n` on every tier script and confirm executable bits
- validate workflow YAML with an available parser
- run tier 1 for each subproject, then every higher tier whose prerequisites are available locally; report commands run, pass/fail, and skipped tiers with reasons
- fix setup failures caused by generated scripts, and report genuine test failures instead of weakening tests
- summarize created files, approved tools, test-to-tier mapping, and remaining CI prerequisites
