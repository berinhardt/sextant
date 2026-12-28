# Tier-1 static tool catalog

Detect the repository's existing configuration and CI usage first; existing tools win. Present a small menu for the languages present, then use only the user's choices.

CI invocations must be check-only. Never run a formatter's write mode in a tier gate. Scope checks to tracked first-party files or source directories, excluding vendored, generated, and build trees.

## Selection rules

- Prefer a tool that already has a config file or runs in existing CI.
- Name the prerequisite: installed locally, installed in CI, container image, or dependency manifest.
- Pin versions when the repository already pins tool versions; otherwise note the CI image needs the tool.
- Flag slow analyzers (for example `clang-tidy` over a large compile database) and offer a scoped invocation.
- If no tool is configured and the user declines new tooling, make tier 1 a clear placeholder.

## Candidate tools by ecosystem

### C / C++

- Format: `clang-format --dry-run --Werror <files>`
- Lint/analyze: `clang-tidy -p <build-dir> <files>` (needs `compile_commands.json`)
- Lint/analyze: `cppcheck --error-exitcode=1 --enable=warning,style,performance,portability <paths>`
- Compiler warnings: enable `-Wall -Wextra -Werror` only if the project already sustains that policy

### CMake

- Lint/format: `cmakelang` (`cmake-format --check`, `cmake-lint`) or `gersemi --check`

### Python

- Format/lint: `ruff format --check <paths>`, `ruff check <paths>`
- Types: `mypy <paths>` or `pyright <paths>`
- Lint alternate: `pylint <paths>` or `flake8 <paths>`

### JavaScript / TypeScript

- Format: `prettier --check <paths>`
- Lint: `eslint <paths>` or `biome check <paths>`
- Types: `tsc --noEmit`

### Go

- Format: `gofmt -l <paths>` (fail if output is non-empty) or `gofumpt -l`
- Vet: `go vet ./...`
- Static analysis: `staticcheck ./...`

### Rust

- Format: `cargo fmt -- --check`
- Lint: `cargo clippy --all-targets -- -D warnings`

### Java / Kotlin

- Format: `spotlessCheck` / `google-java-format --dry-run` / `ktlint`
- Lint/analyze: `checkstyle`, `spotbugs`, `detekt`

### C#

- Format: `dotnet format --verify-no-changes`
- Analyzers: warnings-as-errors or the project's configured analyzer profile

### Ruby

- Format/lint: `rubocop`

### Shell

- Format: `shfmt -d <paths>`
- Lint: `shellcheck <files>`

### YAML / JSON / Markdown / docs

- `prettier --check <paths>`, `yamllint <paths>`, `markdownlint-cli2 <paths>`
- Offer these only when the repository already uses them or the user wants docs/config checks in tier 1

## Common config files to look for

`.clang-format`, `.clang-tidy`, `.editorconfig`, `CMakeLists.txt`, `pyproject.toml`, `setup.cfg`, `.flake8`, `mypy.ini`, `ruff.toml`, `.prettierrc*`, `eslint.config.*`, `.eslintrc*`, `biome.json`, `tsconfig.json`, `package.json`, `go.mod`, `Cargo.toml`, `Gemfile`, `.rubocop.yml`, `.shellcheckrc`, `.yamllint*`.
