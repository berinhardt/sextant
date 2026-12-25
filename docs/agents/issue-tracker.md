# Issue tracker: Gitea

Issues and specs for this repo live as Gitea issues. Use the official Gitea CLI
(`gt`) for all operations.

## Conventions

- **Targeting**: `gt` derives the instance and repository from its host config
  and git remotes. Confirm the target before the first write with
  `gt repo view --no-input --json full_name`, or pass `-R OWNER/REPO`
  explicitly. Never file issues into an unrelated repository.
- **Agent-safe invocation**: pass `--no-input`; supply bodies with
  `--body-file -` and a quoted heredoc (`<<'EOF'`); read with `--json`/`--jq`.
  Never use `--editor`, `--web`, `--select`, or `--interactive`.
- **Create an issue**:
  `gt issue create --no-input --title "..." --body-file - <<'EOF' ... EOF`.
  Labels and assignees use `--label` and `--assignee`; labels must already
  exist (create them with `gt label create`). On stdin bodies `--title` is
  required.
- **Read an issue**:
  `gt issue view <number> --no-input --json number,title,body,state,labels,assignees,blocked_by,blocks`.
  Fetch comments separately with
  `gt issue comment list <number> --no-input --json id,author,body,created_at`
  (`comments` in issue JSON is only a count, and `--comments` cannot be
  combined with `--json`).
- **List issues**:
  `gt issue list --no-input --state open --json number,title,state,labels,updated_at`
  with `--label`, `--kind issues|pulls|all`, `-L` (max 1000), and `--page`.
- **Blocking**: use native issue dependencies:
  `--blocked-by`/`--blocking` on `gt issue create`, and
  `--add-blocked-by`/`--remove-blocked-by`/`--add-blocking`/`--remove-blocking`
  on `gt issue edit`. Requires repository setting `enable_issue_dependencies`
  and write access. Where dependencies are unavailable, fall back to a
  `Blocked by: #N, #N` line at the top of the child body.
- **Comment on an issue**:
  `gt issue comment <number> --no-input --body-file - <<'EOF' ... EOF`.
- **Apply / remove labels**:
  `gt issue edit <number> --add-label "..." --remove-label "..." --no-input`
  (or `--set-labels` to replace). Missing labels error; create them first.
- **Close**: post the explanation, then
  `gt issue close <number> --comment "..." --no-input` (or comment separately
  and run `gt issue close <number> --no-input`). Reopen with `gt issue reopen
  <number> --no-input`.

## When a skill says "publish to the issue tracker"

Create a Gitea issue with `gt issue create`.

## When a skill says "fetch the relevant ticket"

Read the issue with `gt issue view` plus `gt issue comment list` for comments.

## Implementation ticket lifecycle

Applies to spec tickets and their implementation child tickets. For
`wayfinder:task` child tickets, also follow the Wayfinding operations below.

- **Claim before work**: assign the ticket to the driving session with
  `gt issue edit <n> --add-assignee @me --no-input` before implementation
  begins.
- **Verify before close**: acceptance criteria are markdown checkboxes in the
  issue body. Run the required checks and change only verified criteria to
  `- [x]` before closing. Never close a ticket with unchecked criteria.
- **Respect blockers**: close blockers before dependents, using the Blocking
  rules above. If Gitea refuses a close because a dependency is still open,
  finish/close the blocker; do not remove the dependency edge or close
  incomplete work.
- **Close with evidence**: post the verification summary (commands/results and
  any explicit residual risk) with
  `gt issue comment <n> --no-input --body-file - <<'EOF' ... EOF`, then run
  `gt issue close <n> --no-input`.
- **Reopen incomplete work**: if a closed ticket is found to have unchecked or
  unverified criteria, reopen it with the reason via
  `gt issue reopen <n> --no-input --comment "..."` and leave it open until
  verified.

## Wayfinding operations

Used by `/wayfinder`. Gitea has no sub-issues through `gt` 2.3.0; children
point back to the map with `Part of #<map>` at the top of the body.

- **Map**: a single issue labelled `wayfinder:map` holding the Notes /
  Decisions-so-far / Fog body.
- **Child ticket**: an issue with `Part of #<map>` at the top of the body,
  labelled `wayfinder:<type>` (`research`/`prototype`/`grilling`/`task`), and
  linked by native blocking when available. Once claimed, assign it to the
  driving session.
- **Blocking**: see Blocking under Conventions.
- **Frontier query**: open issues carrying `wayfinder:<type>` (excluding the
  map), with no assignee and no open blocker (native `blocked_by` or the
  `Blocked by:` fallback); first by issue number.
- **Claim**: `gt issue edit <n> --add-assignee @me --no-input`, the session's
  first write.
- **Resolve**: `gt issue comment <n> --no-input --body-file -`, then
  `gt issue close <n> --no-input`, then add a context pointer (gist + link) under the map's
  `## Decisions so far` heading.

## Pull requests as a triage surface

**PRs as a request surface: no.** _(Set to `yes` if this repo treats external
PRs as feature requests; `/triage` reads this flag.)_

Gitea shares one number space across issues and pull requests. Use
`gt issue view/edit/comment/close` for shared operations on a PR, and `gt pr ...`
for PR-only operations; `gt issue list --kind pulls` lists PRs.
