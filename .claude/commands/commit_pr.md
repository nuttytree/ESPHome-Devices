---
description: Run pre-commit hooks to a clean state, commit, push, open a PR, merge it, and clean up the branch.
---

Do everything the `commit` command does, then take the change all the way through a merged PR and back to a clean `master`.

Every step below operates on **this repo only** (`nuttytree/ESPHome-Devices`, default branch `master`). Never push to, or open a PR against, `esphome/esphome` or any other upstream — the local `C:\Source\Repos\esphome` and `C:\Source\Repos\esphome.io` working directories are reference checkouts of other people's projects, not targets for this workflow.

1. Follow the `commit` command's steps 1–5 in full: branch check/creation (`f/`/`b/`/`chore/` naming, never commit on `master`), `python -m pre_commit run --all-files` to a clean state, the commit itself (with the `Co-Authored-By: Claude <noreply@anthropic.com>` trailer), and the push (`git push` / `git push -u origin <branch>`). Never skip hooks, never work around a real hook failure.
2. Open the PR **against this repo only** — `nuttytree/ESPHome-Devices`, base branch `master`:

   ```
   gh pr create --base master --title "<title>" --body-file -
   ```

   > **There are three skills named `pr-workflow`; only one is for this repo, and never target `esphome/esphome` or `esphome/esphome.io`.** This repo's own is `.claude/skills/pr-workflow/SKILL.md` and matches the conventions below — that one is fine to consult. The other two live in the local reference checkouts (see CLAUDE.md) and may show as `esphome:pr-workflow` / `esphome.io:pr-workflow`. The `C:\Source\Repos\esphome` one describes contributing to upstream ESPHome core: base on `upstream/dev`, fill in ESPHome's `.github/PULL_REQUEST_TEMPLATE.md`, prefix the title with `[component]`, and run `gh pr create --repo esphome/esphome --base dev`. The `C:\Source\Repos\esphome.io` one describes contributing to the docs site: `gh pr create --repo esphome/esphome.io --base current` (or `next`). All of that is wrong here. They surface as available skills purely because those checkouts are additional working directories. If a `pr-workflow` skill tells you to base on `upstream`, fill in a PR template, or pass `--repo esphome/...`, you have the wrong one — stop and use the conventions below.

   This repo has no PR template and uses no labels. Match the style of recent merged PRs (`gh pr list --state merged --limit 5`, then `gh pr view <n> --json body`):
   - **Title**: sentence-case description of the change, no bracket/component prefix (e.g. "Fix pump anomaly detection: startup window, latching, drift, variance").
   - **Body**: a prose statement of the problem and why it mattered, then a `Changes:` bullet list of what was actually done. Reference related PRs/issues with `#<n>` where relevant, and call out anything that silently changes behaviour on upgrade (e.g. persisted state being discarded).
   - Note how the change was verified (`esphome config <device>.yaml`, or an `esphome compile` if the C++ changed).
3. Wait for CI, then merge. `master` requires all ten checks to pass before a PR can merge — `pre-commit`, `esphome config`, `unit tests`, `host tests`, and `compile pool` / `compile pool-controller` / `compile water-heater` / `compile hvac` / `compile pool-lights` / `compile master-bed` — and `enforce_admins` is on, so this applies to you too. Poll with `gh pr checks <number>`; budget ~6 minutes when everything runs, since the six compiles run in parallel (esp32 ~4 min, esp8266 ~2 min) and the host tests take about as long. A PR only runs the tests and builds it can affect, so some checks finish as skipped or pass in seconds; that counts as passing. This repo only allows squash merges (`allow_squash_merge: true`; `allow_merge_commit`/`allow_rebase_merge` are both `false`), so merge with `gh pr merge <number> --squash`. If `gh` reports it can't merge (conflicts, a failing or non-reporting required check), stop and report rather than forcing it. Don't pass `--delete-branch`: the repo already has `delete_branch_on_merge` enabled, so GitHub deletes the remote branch itself on merge. For a branch with more than one commit, pass `--subject` and `--body` explicitly — the default squash body is `COMMIT_MESSAGES`, which concatenates every commit message rather than reading as one coherent change. See the `pr-workflow` skill for PR body conventions and for what to do if a required check wedges a PR.
4. Switch back to `master`: `git checkout master`.
5. Sync `master`: `git pull` (should fast-forward cleanly since nothing else is committed directly to `master`).
6. Delete the now-merged local branch: `git branch -D <branch>` — use `-D` (force), not `-d`. Because the merge was a squash, the local branch's commits aren't literally an ancestor of the new `master` commit, so `-d`'s "already merged" safety check will refuse to delete it even though the change is fully in `master`. Confirm first (`git log master -1` matches the change, `git status` clean) before force-deleting.
7. Finish with `git status` and `git branch` to confirm you're on an up-to-date `master` with the feature branch gone.
