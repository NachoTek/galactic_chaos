# Issue tracker: Forgejo

Issues and specs for this repo live as **Forgejo issues** in `NachoTek/galactic-chaos`
on code.nachotek.com. Use the Forgejo REST API (`$FORGE_HOST`, default
`https://code.nachotek.com/api/v1`) with a token from `~/.hermes/.env`
(`FORGEJO_ADMIN_TOKEN` broad, `FORGEJO_COS_TOKEN` issue-scoped). GitHub is **not**
used for this repo — never create issues there.

## Conventions

- **Create an issue**: `POST /repos/{owner}/{repo}/issues` with `{"title": "...", "body": "..."}`. Do **not** pass labels in the create body (int64 ids, not names — name strings 422). Create unlabeled, then `PUT /repos/{owner}/{repo}/issues/{n}/labels` with `{"labels": [<ids>]}` (map names→ids via `GET /repos/{owner}/{repo}/labels` first; verify by reading the issue back — label IDs are unstable and stale-id PATCHes are silently ignored).
- **Read an issue**: `GET /repos/{owner}/{repo}/issues/{n}`.
- **List issues**: `GET /repos/{owner}/{repo}/issues?state=open|closed&type=issues`.
- **Comment**: `POST /repos/{owner}/{repo}/issues/{n}/comments` with `{"body": "..."}`.
- **Close**: `PATCH /repos/{owner}/{repo}/issues/{n}` with `{"state": "closed"}` (post the explanation as a comment first).

## Blocking / parenting

Forgejo has no native sub-issues or blocking (`/sub_issues` and `/dependencies`
404). Relationships are a **body convention**: top of the child body carries
`Part of #<parent>` and/or `Blocked by: #<n>, #<n>`; a ticket is unblocked when
every blocker listed is closed. Derive the open-blocker set by resolving those
numbers, never by API fields.

Wayfinding maps follow the same rule: the map issue lists children in its body
task list under the Decisions-so-far/Fog sections; children carry `Part of #<map>`.

## Pull requests as a triage surface

**PRs as a request surface: no.**

## When a skill says "publish to the issue tracker"

Create a Forgejo issue in `NachoTek/galactic-chaos`.

## When a skill says "fetch the relevant ticket"

`GET /repos/NachoTek/galactic-chaos/issues/{n}`.
