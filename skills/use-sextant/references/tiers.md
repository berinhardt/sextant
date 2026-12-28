# Tier classification

Tiers are ordered by cost and moving parts. Put a test in the lowest tier where it fully runs. When two tiers both look plausible, choose the higher tier.

## Tier 1 — static analyzers + linters + formatters

Checks source without running the application or test suites:

- formatter check mode (no autofixing)
- linters and style checks
- static analyzers and type checkers
- generated-file consistency, schema validation, or repository structure checks

Scope these checks to first-party files. Exclude vendored trees (`lib/`, `vendor/`, `third_party/`), build output, and generated files unless the repository already checks them.

If a project has no unit suite, a compile/link check can serve as a tier-2 fallback, not tier 1.

## Tier 2 — pure unit tests

Fast tests of individual modules or functions:

- deterministic and isolated
- in-memory state or temporary directories only
- no network, database server, display/GPU, audio device, or external service
- no launching the full application

## Tier 3 — integration tests

Tests where real components or local infrastructure interact:

- multiple modules or processes wired together
- local filesystem, database, IPC, audio, or other real bounded dependencies
- headless integration paths that do not launch the complete end-user application
- bounded waits are acceptable; avoid arbitrary sleeps

## Tier 4 — end-to-end, smoke, and automated runs

Tests and runs that exercise the complete system or a full delivery path:

- launching the full application, CLI, or service end to end
- smoke runs across platforms, browsers, headless displays, or platforms such as Emscripten/WASM
- full automated suites, long-running soak runs, or sanitizer matrices
- anything needing a display server, browser, hardware device, or network

## Empty tiers

An empty tier is allowed. Its script succeeds with a clear placeholder:

```sh
#!/bin/sh
set -eu

printf '%s/tier4: no tests in this tier yet\n' 'myproject'
```

Record every empty tier in the confirmation summary so the user knows the gate is a placeholder.
