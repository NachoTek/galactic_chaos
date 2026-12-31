# Trusted PR event dispatch

`runtime/dispatch-pr-audit.py` is the trusted admission and job layer between
Forgejo pull request events and the pinned audit worker from
[the full audit gate](full-audit-gate.md). Run it from a reviewed checkout
outside pull request control. Signed Forgejo events only create durable
queued jobs; a separate serial queue consumer executes them without an
operator per PR, and publication remains a separate reviewed action with its
own credential.

## Admission rules

Forgejo 17.0.1 was captured with these headers and actions:

| Change | `X-Forgejo-Event` | `X-Forgejo-Event-Type` | `action` |
|---|---|---|---|
| Open or reopen | `pull_request` | `pull_request` | `opened`, `reopened` |
| New head | `pull_request` | `pull_request_sync` | `synchronized` |
| Retarget or edit | `pull_request` | `pull_request` | `edited` |
| Branch or tag | `push` or `create` | `push` or `create` | — |

The dispatcher verifies `X-Forgejo-Signature` as HMAC-SHA256 over the raw JSON
body. It admits only `pull_request` / `pull_request_sync` events with actions
`opened`, `synchronized` (or `synchronize`), `reopened` and `edited`. Push,
create, tag, closed PR and other events are rejected before API admission. For
`edited`, the payload must carry `changes.ref`; the live PR API decides the
actual target base, not `changes.ref.from` (the capture showed a retarget from
another branch into `main` carrying `changes.ref.from=main`).

The payload repository must be enrolled and its head SHA must be a full
commit. The dispatcher reuses the publisher's Forgejo PR lookup and admission
helpers to verify the returned PR number, open state, base `main` and exact
full head SHA. A closed PR, other base, superseded head, mismatched repository
or reported fork head is not admitted. Unseen heads are admitted without an
external prefetch; the consumer performs the trusted fetch before building.

Delivery UUIDs and repository/PR/head claims are idempotent: a redelivery or a
second event for the already-admitted exact head returns the existing run ID.
A new head gets a new run ID. Rejected and ineligible signed deliveries remain
in the private event log; transient API failures return HTTP 503 without
consuming the delivery.

## Trusted fetch and serial execution

The trusted repository configuration maps each enrolled repository to an
explicit `remote`. Immediately before building, the consumer fetches the
canonical pull request head:

```sh
git fetch --no-tags --no-recurse-submodules --force <remote> \
  +refs/pull/<number>/head:refs/galactic-chaos-audit/fetch/<run-id>
```

It resolves the fetched commit and requires it to equal the admitted full SHA.
It then re-reads the live PR through the API and requires it still to be open,
targeting `main`, at that exact SHA, and checks the trusted policy revision
again. Any mismatch stops before the worker is invoked; fetched-head mismatch
or live-PR drift is recorded as `stale`. Successful objects stay in the trusted
repository for the worker's pinned archive step.

The `consume` command is the automatic serial queue consumer. It holds a
single queue lock, executes one queued job at a time, and is independent of
webhook delivery. `serve` only admits; `consume` drains the queue continuously,
or `--once` drains the currently queued jobs for tests and timers. A job lock
is held for the whole attempt and inherited by the worker process, so a
restart or concurrent command cannot start a second worker for the same job
while the first is still alive.

If a service stops mid-attempt, the running attempt remains recorded. On
startup the consumer (and `recover`, or a direct `retry`) marks abandoned
running attempts `interrupted` only when the job lock is free; active workers
are skipped. `retry` queues a fresh attempt for an interrupted or failed job
without deleting earlier attempts, after which `consume` runs it. Retry is an
operator action so a crash never silently duplicates work.

## Durable records and publication gate

State lives under the private `state_dir` (mode `0700`, files `0600`). Jobs are
atomic JSON records with request metadata, required trusted policy revision,
expected and fetched head SHAs, every attempt, validation result, inspection
record and publication history. Worker private output, archives and receipts
remain there; raw logs never enter the shared evidence archive.

```sh
dispatch=~/repos/galactic-chaos/runtime/dispatch-pr-audit.py
config=~/.config/galactic-chaos-audit/config.json

# Webhook admission service and automatic serial consumer (separate units).
python3 "$dispatch" serve --config "$config"
python3 "$dispatch" consume --config "$config"

# Manual admission after a missed delivery repeats the same API checks.
python3 "$dispatch" manual --config "$config" \
  --repository NachoTek/galactic-chaos --pr 64 --head "$full_head" \
  --reason "webhook relay unavailable"

# Operator recovery for an interrupted or failed job, then let consume run it.
python3 "$dispatch" recover --config "$config"
python3 "$dispatch" retry --config "$config" --run-id "$run_id"

# Review the sanitized archive and upload it through the Home Repo Homecloud procedure.
python3 "$dispatch" inspect --config "$config" --run-id "$run_id" \
  --archive-sha256 "$archive_sha256" --reviewer "$operator" \
  --note "inspected bundle and public PR folder"

# Publication uses the isolated systemd credential unit described below.

python3 "$dispatch" show --config "$config" --run-id "$run_id"
python3 "$dispatch" list --config "$config"
```

`run` invokes only the trusted checkout's `runtime/run-pinned-audit.py`,
`runtime/stage-outcome-evidence.py` and the validation side of
`runtime/publish-outcome-audit.py`. Only a validated archive can be inspected.
`publish` refuses to start without an inspection matching the latest validated
archive and attempt, rechecks the archive digest, requires matching trusted
policy revisions, and reuses the existing publisher, which downloads the
anonymous evidence URL, verifies its SHA-256, re-reads the live PR at the
tested head, posts the status and reads back the exact status ID.

### Archive delivery and Homecloud staging

`stage-outcome-evidence.py` writes the sanitized archive with its members at
the ZIP root: `worker.json`, the scenario logs, `nested/<UTC-run>/` and a
top-level `preview.png` copied byte-for-byte from one required nested seam
capture. The validator accepts older archives without `preview.png`; when it is
present, it must be byte-identical to one of the required
`real-seam-<view>.png` captures. The archive has no wrapper folder and no
nested archive inside it.

After inspecting the job with `show`, extract the exact validated archive to a
fresh staging directory and upload that exact archive with Homecloud
`publish_evidence.py --archive`:

```sh
archive=$(python3 "$dispatch" show --config "$config" --run-id "$run_id" | \
  python3 -c 'import json,sys; print(json.load(sys.stdin)["attempts"][-1]["archive"])')
staged=$(mktemp -d)
python3 -m zipfile -e "$archive" "$staged"
# Inspect "$staged" and confirm its bytes match "$archive" before upload.
python3 ~/repos/home-repo/verification/scripts/publish_evidence.py \
  --pr "$pr_url" --head "$full_head" --staged "$staged" \
  --archive "$archive" --run "$run_id" --json
```

`--staged` must be an exact extraction of the same archive: Homecloud compares
every archive member against it and reads `preview.png` from the archive. Do not
stage a wrapped ZIP, add files, or let Homecloud rebuild the archive from the
directory; repacking changes the SHA-256 and breaks the trusted receipt and
public download verification. Homecloud copies the archive's root
`preview.png` beside `evidence.zip` in the PR folder.

## Worker and publisher separation

The main dispatcher/worker config contains no publisher credential and rejects
`status_token_file`. Worker devices are passed only to the pinned worker from
the trusted checkout. The consumer strips `GALACTIC_CHAOS_STATUS_TOKEN` from
the worker, staging and validation environments; the bwrap worker runs with
read-only source/harness mounts and private output only.

Publication uses a separate `publisher.json` with its own policy revision,
trusted checkout, API root and a `status_token_file` supplied by systemd. The token is
read only by the `publish` process, passed only as
`GALACTIC_CHAOS_STATUS_TOKEN` to the publisher subprocess, and never written to
job records, command lines or logs. `publish` also takes the per-job lock and
store lock and updates the durable job record, so it must run as the state
owner with write access to the mode-`0700` state directory, `locks/`, `jobs/`,
`archives/` and `receipts/`. The store intentionally rejects group or world
access; do not widen those permissions or grant another Unix user state access.

Run `serve` and `consume` under the trusted audit service identity (the state
owner) with access to the private state directory and read-only API
token/webhook secret, but no status token. Store the publisher status token in
a root-owned mode-`0600` source outside the service account's access, such as
`/etc/credstore/galactic-chaos-audit-status-token`, and run publication through
an isolated one-shot systemd unit as the state owner:

```sh
sudo systemd-run --wait --pipe --collect \
  --unit=galactic-chaos-audit-publish.service \
  --property=User=audit \
  --property=LoadCredential=status-token:/etc/credstore/galactic-chaos-audit-status-token \
  /usr/bin/python3 /home/audit/repos/galactic-chaos/runtime/dispatch-pr-audit.py \
  publish --config /home/audit/.config/galactic-chaos-audit/config.json \
  --publisher-config /home/audit/.config/galactic-chaos-audit/publisher.json \
  --run-id "$run_id" --evidence-url "$public_archive_url"
```

Set `publisher.json`'s `status_token_file` to
`/run/credentials/galactic-chaos-audit-publish.service/status-token`. The
webhook and consumer units do not load that credential and cannot read the
root-owned source; systemd exposes it only inside the isolated publisher unit,
which reads it there and passes it only to the publisher subprocess
environment. Harden those long-running units away from the credential runtime
path too (for example `InaccessiblePaths=/run/credentials`; the bwrap worker
already has a private `/run`), and never pass `GALACTIC_CHAOS_STATUS_TOKEN`
into them. Keep both trusted checkouts pinned to the same required
`policy_revision`; admission, execution and publication each re-read Git HEAD
and require equality with the pinned revision.

## Plasma pilot image

Build the [Arch pilot image](../../.forgejo/audit-dispatch/Dockerfile.arch)
from the trusted checkout. Plasma 6.8 supplies the containment-capture API.
The `plasma-pa` package supplies the volume module loaded by notifications
during the clean-QML check. The image build verifies both dependencies.
Keep the trusted pilot container separate from ordinary Forgejo Actions jobs.

## Deployment

1. Prepare a trusted Galactic Chaos checkout at the reviewed revision and a
   trusted repository path where fetches land. Configure an explicit remote per
   enrolled repository (for example the Forgejo clone URL). Pin
   `policy_revision`; it is required. No PR prefetch is needed before admission.
2. Create the state-owner config directory as mode `0700`. Put the main config
   there plus mode-`0600` read-only API token and webhook signing secret. Put
   `publisher.json` in a state-owner or root-readable location; it contains the
   runtime credential path for `status_token_file`, not the token value. Store
   the status write token separately in a root-owned mode-`0600` source such as
   `/etc/credstore/galactic-chaos-audit-status-token` outside the service
   account's access, loaded only by the isolated publisher unit.
3. Install and enable the webhook and consumer units from
   `.forgejo/audit-dispatch/`:

   ```sh
   sudo cp .forgejo/audit-dispatch/galactic-chaos-audit-*.service \
     /etc/systemd/system/   # or install as user units under ~/.config/systemd/user
   ```

   Adjust `ExecStart` paths to match the trusted checkout and config location.
   `serve` binds loopback only (default `127.0.0.1:18776`, path `/`). `consume`
   is the automatic serial executor. Check `GET /health` returns HTTP 204. Run
   publication through the isolated `galactic-chaos-audit-publish.service`
   handoff above; do not add the status credential to these two units.
4. Connect Forgejo with the private relay pattern from
   `.forgejo/audit-dispatch/` (`forward.py`, `start-relay.sh`,
   `galactic-chaos-audit-relay.service`) using opsdocker bridge
   `172.18.0.1:18775` to workstation loopback `18776`. Configure the repository
   webhook as `type=forgejo`, `content_type=json`, active, signed with the
   configured secret, subscribed to `pull_request` and `pull_request_sync`.
   Other events are still rejected if delivered.
5. Keep the private state directory, raw worker output, receipts, event log and
   every attempt through the rollout retention period. Only the sanitized
   archive is copied to the reviewed PR evidence folder, using `--archive`
   with its exact extracted staging directory as described above. The
   maintainer owns retention and cleanup; no production changes are performed
   by the dispatcher.

### Main config example

```json
{
  "schema_version": 1,
  "api_root": "https://code.nachotek.com/api/v1",
  "repositories": {
    "NachoTek/galactic-chaos": {
      "remote": "ssh://git@code.nachotek.com:2422/NachoTek/galactic-chaos.git"
    }
  },
  "api_token_file": "/home/audit/.config/galactic-chaos-audit/api-token",
  "webhook_secret_file": "/home/audit/.config/galactic-chaos-audit/webhook-secret",
  "state_dir": "/var/lib/galactic-chaos-audit/state",
  "trusted_checkout": "/home/audit/repos/galactic-chaos",
  "repository_path": "/home/audit/repos/galactic-chaos",
  "policy_revision": "<reviewed full commit SHA>",
  "worker": {
    "render_node": "/dev/dri/renderD128",
    "render_support_devices": ["/dev/nvidia0"]
  },
  "listen": "127.0.0.1:18776",
  "webhook_path": "/"
}
```

### Publisher config example

```json
{
  "schema_version": 1,
  "api_root": "https://code.nachotek.com/api/v1",
  "status_token_file": "/run/credentials/galactic-chaos-audit-publish.service/status-token",
  "policy_revision": "<same reviewed full commit SHA>",
  "trusted_checkout": "/home/audit/repos/galactic-chaos"
}
```

## Rollout checks

For AUDIT-03, replay signed `opened`, `synchronized`, `reopened` and retarget
`edited` deliveries, closed/other-base/stale/fork PRs, push and tag events and
a duplicate delivery. Confirm only eligible events create queued jobs,
duplicates return the existing run ID, new heads create fresh run IDs, and the
automatic `consume` service builds unseen fetched heads without operator `run`.
Exercise a wrong fetched object, live PR drift and interrupted running attempt:
the worker must not start on mismatch, recovery must mark the abandoned attempt
interrupted, and operator `retry` followed by `consume` must create a new
attempt while preserving the old one. Confirm publication is refused without
matching inspection, accessible evidence and matching trusted policy revision.
