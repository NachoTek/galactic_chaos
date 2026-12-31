# Trusted outcome evidence validator

Run `runtime/validate-outcome-evidence.py` from the reviewed policy revision.
It evaluates a staged outcome bundle against the `verification.json` from
that revision. The [publishing job](full-audit-gate.md#local-jobs) invokes it
before verifying the review download and writing the Forgejo status.

## Invocation

```sh
python3 runtime/validate-outcome-evidence.py \
  --bundle /path/to/staged-bundle \
  --metadata /path/to/trusted-receipt.json \
  --json
```

Exit codes are 0 for a valid bundle, 1 for a rejection and 2 for incorrect
command-line usage. The JSON result contains the evaluated head, run ID,
profiles, check results and validation errors.

The dispatcher supplies the expected `head` and `run_id` in a separate
receipt. The optional `schema_version` is 1. The publishing job also uses
the receipt's `archive_sha256`, `repository` and `pr`. Preserve the receipt
through the trusted handoff.

## Evidence bundle

Use `runtime/stage-outcome-evidence.py` to select the receipt, assertion lines,
Plasma evidence and numeric pace traces. Inspect the archive and both seam
images before sharing. Keep the private worker output on the runner.

```text
preview.png
worker.json
native-suite.log
viewer-windows.log
viewer-cli.log
viewer-seed-roundtrip.log
render-contracts.log
nested-plasma-dual-1080p.log
nested/<UTC-run>/
  summary.txt
  views.txt
  topology.json
  real-seam.log
  real-seam-pixels.log
  real-seam-<view>.png
  pace/
    meta.json
    windows.tsv
    monitor.jsonl
    service.log
    settings-probe.log
```

`preview.png` at the bundle root is optional for older archives. New staged
archives include a byte-for-byte copy of one required nested seam capture; if
`preview.png` is present it must exactly match a required
`real-seam-<view>.png` capture. This lets Homecloud `publish_evidence.py
--archive` copy the preview beside the exact validated archive without
repacking it.

The worker receipt names the tested `head` and `run_id` and lists each check
with `id`, `profile`, `status`, `exit_code` and `log`. The validator checks
that all six expected checks passed with exit code 0 and that their
transcripts contain the required CTest and Viewer outcomes, including the
current rendered-contract inventory such as `render-worldview-pixels` and the
Viewer arrangement checks. It rejects unknown evidence files, links, special
files and oversized inputs.

The nested report must show two adjacent 1920×1080 logical outputs at DPR 1,
a complete zero-skip result and the required slicing, seam, pace,
missing-module and teardown checks. The validated seam evidence contains
matching render ticks for the body and both painted views, the five pixel
assertions, and two complete 1920×1080 PNG captures. The existing shared
pace analyzer recomputes the capacity-aware classification for the dense
staged run from the retained numeric traces. Its commit must match the
trusted head.

Run the local boundary tests with
`python3 -m unittest discover -s tests/python -v`.
