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
