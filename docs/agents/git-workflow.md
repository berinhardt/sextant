# Git workflow

Classic Gitflow with a chore branch for cleanup and administration.

## Branches

- `master` — stable/released history; only receives merges and tags.
- `develop` — integration branch for completed work.
- `feature/<slug>` — normal feature work; branch from `origin/develop`, merge back into `develop`.
- `release/<version>` — release stabilization; branch from `origin/develop`.
- `hotfix/<slug>` — urgent production fixes; branch from `origin/master`.
- `chore/<slug>` — cleanup, tooling, documentation, and administrative work; branch from `origin/develop`, merge back into `develop`.

`<slug>` is lowercase kebab-case; `<version>` is the release version (e.g.
`1.2.3`). No direct commits to `master` or `develop`.

## Start from remote HEAD

- Run `git fetch origin --prune` before creating any branch or worktree.
- Branch from the remote-tracking ref, never from stale local `develop` or
  `master`: `origin/develop` for `feature/*`, `chore/*`, and `release/*`,
  `origin/master` for `hotfix/*` (for example,
  `git worktree add <path> -b feature/<slug> origin/develop`).
- Verify the new branch's base commit matches `origin/<base>` before editing.
  If the local base branch is ahead of or diverged from its remote, stop and
  ask the user rather than silently branching from it.
- When reusing an existing branch/worktree for a sequential issue series, fetch
  and fast-forward it from its upstream when clean; do not recreate it.

## Merge rules

- Use `--no-ff` merge commits to preserve branch history.
- Do not rebase shared branches.
- Merge `release/*` and `hotfix/*` into `master`, tag the release on `master`,
  then back-merge into `develop`.
- Delete merged branches and remove their worktrees after merge.
- Require the fast verification gate (`scripts/test.sh`) before merging into
  `develop`, and required acceptance checks before release/hotfix merges to
  `master`.
- Protect `master` and `develop` in Gitea and enforce branch naming/checks where possible.

## Worktrees

- Agents doing hands-on work (diagnosis, implementation, ticket work) use a
  dedicated linked worktree on its own branch; never edit or commit in the
  main checkout.
- After fetching, create one with
  `git worktree add <path> -b <branch> origin/<base>`, verify the branch/base
  before editing, and run all commands, tests, and commits inside that
  worktree.
- Do not share a worktree between concurrent agents or unrelated tickets; the
  sequential issue series below deliberately reuses one worktree.
- A sequential issue series handled by one agent (`implement #1`, then `#2`, then
  `#3`) uses one linked worktree/branch created by the first issue; later issues
  reuse it unless the user asks for a separate branch.
- Merge with `--no-ff`. Remove the linked worktree and delete the merged
  branch after merge, or let `/pr` clean them up when the operator says
  `cleanup` after its CI checks are green.
  Never remove the main checkout or another agent's worktree.
