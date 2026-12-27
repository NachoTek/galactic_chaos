## Agent skills

### Issue tracker

Issues live in the **Forgejo** repo `NachoTek/galactic-chaos` (code.nachotek.com:2422). See `docs/agents/issue-tracker.md`. (GitHub is unused for this repo.)

### Triage labels

Five default roles: `needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: root `GLOSSARY.md` plus `docs/adr/`. See `docs/agents/domain.md`.

### Merge policy

Merge changes into protected `main` through a Forgejo pull request. The owner
authorizes agents to squash-merge in-scope PRs once CI passes on the current PR
head and Forgejo reports the PR is mergeable. Human approval is optional.
Proceed without requesting a human review or a separate merge confirmation.
Honor an explicit request to leave the PR open, including `full-stop`.

Every PR needs a comment with at least one inline screenshot showing the
change on the tested head. Verify it renders before approval or merge.

Before merging, follow [PR evidence](VERIFICATION.md#pr-evidence). Confirm
the public read-only PR link, recheck each cited ZIP against its original SHA-256,
and post and read back the merge comment on the tested head. Stop if any
of these checks fail or the required evidence is unavailable.

<!-- BEGIN MANAGED: verification -->
## Verification

Managed by `~/repos/home-repo/verification/scripts/verify.py`; keep custom
project notes outside this block.

- Project guide: `VERIFICATION.md`
- Configuration: `verification.json`
- Evidence directory: `.verification/` (Git-ignored)
- Before completion, you MUST read `VERIFICATION.md` and `~/repos/home-repo/verification/skills/verify-work/SKILL.md`
  (read the file directly when skills are not installed) and follow it.
- For review, you MUST read `VERIFICATION.md` and `~/repos/home-repo/verification/skills/review-verification/SKILL.md`
  (read the file directly when skills are not installed) and follow it.
- Run checks: `python3 ~/repos/home-repo/verification/scripts/verify.py audit --project .`
- Check setup: `python3 ~/repos/home-repo/verification/scripts/verify.py doctor --project .`
- Validate evidence: `python3 ~/repos/home-repo/verification/scripts/verify.py validate-report --project .`
<!-- END MANAGED: verification -->
