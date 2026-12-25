# Forgejo CI webhook dry run

Forgejo starts CI for pull requests targeting `main`. A repository webhook
subscribes to terminal workflow results and forwards them through the private
relay to T3 Code. T3 verifies the Forgejo signature, checks the enrolled PR
against Forgejo, and records the decision and proposed `/chief-of-staff`
prompt. Review it in **T3 → Workflows → All runs**. This workflow has no agent
steps.

The `forgejo-ci-dry-run` workflow runs on the workstation that owns the Home
Repo. Install [the workflow](../../.forgejo/t3-ci-dry-run/workflow.ts) as
`~/.t3/workflows/forgejo-ci-dry-run.ts`. Place the relay scripts in
`~/.t3/forgejo-ci-dry-run/relay/` and install the accompanying systemd user
unit. T3 must be listening on workstation loopback port 3773. The relay uses
the operator's SSH access to `opsdocker` and accepts deliveries from the
Forgejo container on its Docker bridge.

The workflow reads its repository and CI workflow allowlist from
`~/.t3/forgejo-ci-dry-run/config.json`. For Galactic Chaos, the workflow ID is
`ci.yml`. The project owner enrolls internal PR numbers under `pullRequests`.
The webhook signing secret and Forgejo API token are separate private files
named `secret` and `api-token` in that same directory. Keep both out of Git.
The API only needs read access to the repository's pull requests.

To check the relay from Forgejo, request its `/health` endpoint and expect
HTTP 204. Use `t3 workflow hooks` privately to locate the hook path. After a
real enrolled PR completes CI, inspect the workflow result for
`signature: verified`, `decision: eligible`, and the Home Repo prompt.
