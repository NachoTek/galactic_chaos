"""Trusted serial queue consumer for approved Forgejo PR events."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import signal
import sys
import threading

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audit_dispatch import (  # noqa: E402
    AdmissionBlockedError, AuditDispatchError, JobStore, admit_manual,
    consume_jobs, create_webhook_server, inspect_job, load_config,
    load_publisher_config, publish_job, recover_interrupted_jobs, retry_job, run_job,
)


def _print(value):
    print(json.dumps(value, indent=2, sort_keys=True))


def _load(args):
    return load_config(args.config)


def serve(args):
    config = _load(args)
    server = create_webhook_server(config, listen=args.listen or config["listen"])
    print(f"audit dispatch webhook listening on {server.server_address[0]}:"
          f"{server.server_address[1]} path {config['webhook_path']}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


def manual(args):
    decision = admit_manual(_load(args), args.repository, args.pr, args.head, reason=args.reason)
    _print(decision)
    return 0 if decision.get("decision") in ("admitted", "duplicate") else 1


def consume(args):
    config = _load(args)
    stop = threading.Event()
    if not args.once:
        for number in (signal.SIGTERM, signal.SIGINT):
            signal.signal(number, lambda *_: stop.set())
    recovered = consume_jobs(config, once=args.once, poll_seconds=args.poll_seconds,
                              stop_event=stop)
    if recovered:
        print(f"recovered interrupted jobs: {', '.join(recovered)}", file=sys.stderr)
    return 0


def run(args):
    job = run_job(_load(args), args.run_id)
    _print(job)
    return 0 if job.get("state") == "ready" else 1


def retry(args):
    _print(retry_job(_load(args), args.run_id))
    return 0


def recover(args):
    config = _load(args)
    _print(recover_interrupted_jobs(JobStore(config["state_dir"])))
    return 0


def inspect(args):
    _print(inspect_job(_load(args), args.run_id, args.archive_sha256,
                       args.reviewer, args.note))
    return 0


def publish(args):
    job = publish_job(_load(args), load_publisher_config(args.publisher_config),
                      args.run_id, args.evidence_url)
    attempts = job.get("attempts") or []
    publishes = attempts[-1].get("publish_attempts") if attempts else []
    if publishes and publishes[-1].get("result") is not None:
        _print(publishes[-1]["result"])
        return 0
    if publishes:
        print(f"audit dispatch: {publishes[-1].get('error') or 'status publication failed'}",
              file=sys.stderr)
    return 1


def show(args):
    _print(JobStore(_load(args)["state_dir"]).load_job(args.run_id))
    return 0


def list_jobs(args):
    store = JobStore(_load(args)["state_dir"])
    rows = []
    for path in sorted((store.root / "jobs").glob("*.json")):
        job = store.load_job(path.stem)
        rows.append({"run_id": job["run_id"], "state": job["state"],
                     "repository": job["repository"], "pr": job["pr"],
                     "head": job["head"], "attempts": len(job["attempts"])})
    _print(rows)
    return 0


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    for name, handler, help_text in (
        ("serve", serve, "run the signed webhook receiver on loopback"),
        ("consume", consume, "serially execute queued jobs independently of HTTP"),
        ("recover", recover, "mark abandoned running attempts interrupted"),
        ("list", list_jobs, "list durable job summaries"),
    ):
        p = sub.add_parser(name, help=help_text)
        p.add_argument("--config", required=True, type=Path)
        if name == "serve":
            p.add_argument("--listen")
        if name == "consume":
            p.add_argument("--once", action="store_true")
            p.add_argument("--poll-seconds", type=float, default=2.0)
        p.set_defaults(handler=handler)
    p = sub.add_parser("manual", help="repeat API admission checks for a PR head")
    p.add_argument("--config", required=True, type=Path)
    p.add_argument("--repository", required=True)
    p.add_argument("--pr", required=True, type=int)
    p.add_argument("--head", required=True)
    p.add_argument("--reason")
    p.set_defaults(handler=manual)
    for name, handler, help_text in (
        ("run", run, "execute one queued job directly"),
        ("retry", retry, "queue another attempt for a retryable or interrupted job"),
        ("show", show, "read a durable job record"),
    ):
        p = sub.add_parser(name, help=help_text)
        p.add_argument("--config", required=True, type=Path)
        p.add_argument("--run-id", required=True)
        p.set_defaults(handler=handler)
    p = sub.add_parser("inspect", help="record review of the validated archive")
    p.add_argument("--config", required=True, type=Path)
    p.add_argument("--run-id", required=True)
    p.add_argument("--archive-sha256", required=True)
    p.add_argument("--reviewer", required=True)
    p.add_argument("--note", required=True)
    p.set_defaults(handler=inspect)
    p = sub.add_parser("publish", help="verify access and publish the audit status")
    p.add_argument("--config", required=True, type=Path)
    p.add_argument("--publisher-config", required=True, type=Path)
    p.add_argument("--run-id", required=True)
    p.add_argument("--evidence-url", required=True)
    p.set_defaults(handler=publish)
    return parser


def main(argv=None):
    os.umask(0o077)
    args = build_parser().parse_args(argv)
    try:
        return args.handler(args)
    except (AuditDispatchError, AdmissionBlockedError, OSError) as error:
        print(f"audit dispatch: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
