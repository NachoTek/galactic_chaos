# Full outcome audit gate

The initial gate covers the automated desktop, CLI, visual-design and
animation checks in [verification.json](../../verification.json).
The remaining manual [#43](https://code.nachotek.com/NachoTek/galactic-chaos/issues/43)
scenarios and physical-output checks follow [the project target matrix](../../VERIFICATION.md).
The rollout is tracked in [#64](https://code.nachotek.com/NachoTek/galactic-chaos/issues/64).

## Execution and publishing boundary

Use an authorized test repository on Forgejo and an isolated Plasma Wayland
runner before enrolling the production repository. Record the Forgejo version,
runner image and platform versions, publisher identity, and trusted policy
revision for every attempt.

1. Admit pull requests to `main` on the enrolled repository. Verify the
   current repository, PR number, open state, target and head with Forgejo.
   Resolve the exact full head SHA. Include retargeting to `main` in trigger
   testing. A manual dispatch, if needed, must repeat the same admission checks.
   Use the [trusted PR event dispatcher](audit-dispatch.md) for signed
   `pull_request` admission, trusted canonical PR head fetch, automatic serial
   job execution, manual admission and the inspected-evidence publication gate.
2. The trusted dispatcher assigns a unique run ID and pins the inventory and
   harness to a reviewed revision. Stage the PR source at the admitted SHA.
   Run the four profiles against it. Keep the harness and its inputs outside
   PR control. The worker must have no publisher credentials, live desktop
   sockets, internal-network access, or privileged host mounts. Keep request
   metadata and the actual checked-out SHA in the trusted job record.
3. Transfer only the sanitized evidence for that run to the trusted validator.
   The validation job receives the expected SHA, run ID and artifact identity
   from the dispatcher. Validate each required scenario and its evidence,
   including Viewer seed round-trip and the staged dual-1080p run at 1×.
   The nested run must include the live same-tick seam observation and the
   capacity-aware pace result. A missing observation is a failed gate.
4. Publish only inspected, sanitized artifacts. For Galactic Chaos, use
   [Homecloud](https://homecloud.nachotek.com) and follow the Home Repo
   `verification/integrations/nextcloud.md` procedure. Scope the
   link to the PR and put each run in a separate directory under its full
   head SHA. Verify download and checksum from the review link before
   publishing success. Keep raw logs in the private runner evidence store.
   Record the storage location, access and expiry in the rollout record.
   The maintainer owns retention and cleanup, including after merge.
5. The trusted publisher re-reads the PR immediately before writing the
   status. Publish success on the tested SHA only if it is still the
   current head of an open PR to `main` and validated evidence is available
   to reviewers. Read the new status back by exact SHA and stable context.
   Gate success must be attributable to the trusted publisher. Validate the
   write permissions of job tokens and the effective branch rule before
   relying on context matching.

## Local jobs

Pin this code and `verification.json` to the same reviewed revision.
The local worker needs the [project prerequisites](../../VERIFICATION.md#run-the-checks),
Python 3.12+, and Bubblewrap with unprivileged user namespaces. It uses Mesa
software rendering, a private PID and network namespace, read-only source and
harness mounts, and private writable build and evidence directories.
If KWin requires a DRM render device, supply the isolated runner's device
with `--render-node /dev/dri/renderD128`. The worker attaches it only for
the nested Plasma lane and mounts the runner's device inventory read-only
so KWin can discover it. Run this mode on a dedicated runner.
For NVIDIA EGL, pass the assigned card's driver devices with repeated
`--render-support-device` arguments. The worker attaches them only for
that nested lane.

Run the worker without publishing credentials. The dispatcher supplies the
tested Git object and run ID. Each attempt needs a new private output path.

```sh
python3 runtime/run-pinned-audit.py --repository "$source_repo" \
  --head "$head" --run-id "$run_id" --private-output "$private_output"
python3 runtime/stage-outcome-evidence.py --private-output "$private_output" \
  --archive "$evidence_zip"
```

The archive contains the sanitized evidence at its root, including `preview.png`
copied byte-for-byte from one required nested seam capture for the Homecloud
screenshot comment. The validator accepts older archives without `preview.png`;
if present, it must exactly match a required `real-seam-<view>.png` capture.

Carry the archive SHA-256 printed by staging in the trusted run receipt
alongside `head`, `run_id`, `repository` (owner/name), and `pr` (an integer).
Transfer that receipt independently of the archive. Validate the archive
from a clean trusted checkout. Supply just the archive and receipt to run
validation locally. Validation-only mode preserves the validator's human
`VALID`/`INVALID` output and exit status.

```sh
python3 runtime/publish-outcome-audit.py --archive "$evidence_zip" --metadata "$receipt"
```

After inspecting the archive and making it available to reviewers, run the
publisher with `GALACTIC_CHAOS_STATUS_TOKEN` available only in its environment.
Use the anonymous archive download URL for `--evidence-url`. With publishing
arguments, stdout is exactly the JSON status readback returned by the
publisher.

```sh
python3 runtime/publish-outcome-audit.py --archive "$evidence_zip" --metadata "$receipt" \
  --api-root "$forgejo_api" --repository "$repository" --pr "$pr" --evidence-url "$download_url"
```

For Homecloud, publish the exact validated ZIP with
`publish_evidence.py --archive "$evidence_zip"` and point `--staged` at a fresh
exact extraction of that same archive (not a re-zipped directory or an outer
archive containing `evidence.zip`). Repacking changes the ZIP SHA-256 and
breaks the receipt, download verification and merge checksum. Follow the
[exact archive staging steps](audit-dispatch.md#archive-delivery-and-homecloud-staging).

The worker rejects changes to the candidate's `verification.json` relative to
the pinned policy. Review policy changes separately and update the trusted
policy before using them as a merge requirement.

## Rollout

Follow Home Repo's `verification/integrations/forgejo.md` staged enforcement
procedure. Record all attempts and independently review the evidence before
enabling the live context.

| Check | Test-repository exercise | Readback |
|---|---|---|
| AUDIT-01 | Repeat the four-profile run and merge an eligible PR | Current SHA's audit status from the API, reviewer-accessible report and nested Plasma evidence, merge result |
| AUDIT-02 | Send a failed or skipped check, incomplete or inaccessible artifact, omitted or altered requirement, and stale head | Rejection for each case, current SHA without audit success, actual merge attempt denied with native CI green |
| AUDIT-03 | Update a passing PR, retarget to `main`, open a PR to another branch, and push a standalone branch and tag | Run and status history, fresh head requiring a new audit, only eligible events dispatching |
| AUDIT-04 | Append the observed status context to the live `main` rule after the test results are accepted | Before and after rule readback, positive and blocked merge demonstrations |

To roll back live enforcement, remove the audit context from the branch rule
and preserve the native CI context and other protection settings. Read the
rule back after the change and retain the attempt history.

## Branch rule preflight

The live Forgejo 17.0.1 rule readback on 2026-12-27 showed
`CI / build-and-test (pull_request)` as the sole required context, with
direct pushes disabled and the rule applied to administrators.

A disposable local Forgejo 17.0.1 repository exercised the merge endpoint
with synthetic statuses and a candidate `outcome-verification/full-audit`
context alongside the native context.

| Input | Merge request |
|---|---|
| Native success, audit absent | HTTP 405, required status checks unsuccessful |
| Native success, audit failure | HTTP 405, required status checks unsuccessful |
| Native success on a new head, audit success on the prior head | HTTP 405, required status checks unsuccessful |
| Both statuses successful on the current head | HTTP 200, merged state confirmed by PR readback |

The preflight verifies status enforcement mechanics. The audit runner and
publisher still need an end-to-end run, including independent evidence review
and event coverage, before changing the live rule.
