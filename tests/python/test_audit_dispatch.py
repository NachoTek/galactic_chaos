"""Focused tests for trusted PR admission, queue execution and publishing."""
from __future__ import annotations

import hashlib
import hmac
import http.client
import http.server
import json
import os
import socket
import ssl
import stat
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = ROOT / "runtime"
sys.path.insert(0, str(RUNTIME))
import audit_dispatch  # noqa: E402

REPOSITORY = "NachoTek/galactic-chaos"
OTHER_REPOSITORY = "NachoTek/other"
PR_NUMBER = 64
PULL_NUMBER = 65
WEBHOOK_SECRET = "webhook-secret-0123456789abcdef"
API_TOKEN = "forgejo-read-token-0123456789abcdef"
STATUS_TOKEN = "forgejo-write-token-0123456789abcdef"
CONTEXT = "outcome-verification/full-audit"


class _Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *args):
        pass

    def do_GET(self):
        path = urlsplit(self.path).path
        self.server.requests.append((self.command, path, dict(self.headers)))
        status, payload = self.server.route(self.command, path)
        body = payload if isinstance(payload, bytes) else json.dumps(payload).encode()
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(body)


class _Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, route, ssl_context):
        super().__init__(("127.0.0.1", 0), _Handler)
        self.route = route
        self.requests = []
        self.ssl_context = ssl_context
        self.thread = threading.Thread(target=self.serve_forever, daemon=True)
        self.thread.start()

    def get_request(self):
        sock, address = super().get_request()
        return self.ssl_context.wrap_socket(sock, server_side=True), address

    def handle_error(self, *args):
        pass

    @property
    def api_root(self):
        return f"https://127.0.0.1:{self.server_address[1]}/api/v1"

    def close(self):
        self.shutdown()
        self.server_close()
        self.thread.join(timeout=5)


def _certificate():
    directory = tempfile.TemporaryDirectory(prefix="audit-dispatch-test-")
    cert, key = Path(directory.name) / "cert.pem", Path(directory.name) / "key.pem"
    subprocess.run(
        [
            "openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-days", "2", "-subj", "/CN=127.0.0.1",
            "-addext", "subjectAltName=IP:127.0.0.1",
            "-keyout", str(key), "-out", str(cert),
        ],
        check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
    return directory, cert, key


def _git(repository: Path, *args):
    return subprocess.check_output(
        ["git", "-C", str(repository), *args], text=True).strip()


def _git_run(repository: Path, *args):
    subprocess.run(["git", "-C", str(repository), *args], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def _git_repo(directory: Path, filename: str, content: str):
    subprocess.run(["git", "init", "-q", str(directory)], check=True)
    _git_run(directory, "config", "user.name", "test")
    _git_run(directory, "config", "user.email", "test@example.invalid")
    (directory / filename).write_text(content, encoding="utf-8")
    _git_run(directory, "add", filename)
    _git_run(directory, "commit", "-qm", "fixture")


FAKE_WORKER = """#!/usr/bin/env python3
import argparse, json, os, sys
from pathlib import Path
parser = argparse.ArgumentParser()
parser.add_argument("--repository", required=True)
parser.add_argument("--head", required=True)
parser.add_argument("--run-id", required=True)
parser.add_argument("--private-output", required=True, type=Path)
parser.add_argument("--render-node")
parser.add_argument("--render-support-device", action="append", default=[])
args = parser.parse_args()
control = Path({control_dir!r})
mode = (control / "worker_mode").read_text().strip() if (control / "worker_mode").exists() else "pass"
args.private_output.mkdir(mode=0o700)
(control / "worker-invocations.jsonl").open("a").write(json.dumps({{
    "argv": sys.argv[1:],
    "token_present": "GALACTIC_CHAOS_STATUS_TOKEN" in os.environ,
}}) + "\\n")
if mode == "fail":
    raise SystemExit(7)
if mode == "bad_receipt":
    (args.private_output / "worker.json").write_text(json.dumps({{
        "head": args.head, "run_id": "wrong", "checks": [],
    }}) + "\\n")
    raise SystemExit(0)
(args.private_output / "worker.json").write_text(json.dumps({{
    "head": args.head, "run_id": args.run_id,
    "checks": [{{"id": "fake", "profile": "desktop", "status": "passed", "exit_code": 0, "log": "fake.log"}}],
}}) + "\\n")
"""

FAKE_STAGE = """#!/usr/bin/env python3
import argparse, hashlib, json
from pathlib import Path
parser = argparse.ArgumentParser()
parser.add_argument("--private-output", required=True, type=Path)
parser.add_argument("--archive", required=True, type=Path)
args = parser.parse_args()
worker = json.loads((args.private_output / "worker.json").read_text())
data = ("sanitized archive " + worker["run_id"] + "\\n").encode()
with args.archive.open("xb") as handle:
    handle.write(data)
print(hashlib.sha256(data).hexdigest())
"""

FAKE_PUBLISHER = """#!/usr/bin/env python3
import argparse, hashlib, json, os, sys
from pathlib import Path
parser = argparse.ArgumentParser()
parser.add_argument("--archive", required=True, type=Path)
parser.add_argument("--metadata", required=True, type=Path)
parser.add_argument("--api-root")
parser.add_argument("--repository")
parser.add_argument("--pr", type=int)
parser.add_argument("--evidence-url")
args = parser.parse_args()
control = Path({control_dir!r})
archive_digest = hashlib.sha256(args.archive.read_bytes()).hexdigest()
receipt = json.loads(args.metadata.read_text())
if receipt.get("archive_sha256") != archive_digest:
    parser.exit(1, "receipt digest mismatch\\n")
if not args.api_root:
    sys.exit(0)
mode = (control / "publish_mode").read_text().strip() if (control / "publish_mode").exists() else "pass"
token = os.environ.get("GALACTIC_CHAOS_STATUS_TOKEN")
(control / "publish-invocations.jsonl").open("a").write(json.dumps({{
    "argv": sys.argv[1:], "token": token,
}}) + "\\n")
if token != {status_token!r}:
    parser.exit(1, "wrong token\\n")
if mode == "fail":
    parser.exit(1, "synthetic publish failure\\n")
print(json.dumps({{
    "id": 91, "sha": receipt["head"], "context": {context!r},
    "status": "success", "target_url": args.evidence_url,
}}))
"""


class AuditDispatchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cert_dir, cert, key = _certificate()
        cls.ssl_context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        cls.ssl_context.load_cert_chain(str(cert), str(key))
        cls.cert_path = Path(cls.cert_dir.name) / "cert.pem"

    @classmethod
    def tearDownClass(cls):
        cls.cert_dir.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="audit-dispatch-case-")
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.old_cert = os.environ.get("SSL_CERT_FILE")
        os.environ["SSL_CERT_FILE"] = str(self.cert_path)
        self.addCleanup(self._restore_env)

        self.pull_heads = {}
        self.pr_response = {}
        self.api_status = 200
        self.api_body = None
        self.forgejo = _Server(self._api_route, self.ssl_context)
        self.addCleanup(self.forgejo.close)

        self.remote = self.base / "remote"
        self.repo = self.base / "repo"
        self.trusted = self.base / "trusted"
        self.control = self.base / "control"
        self.state = self.base / "state"
        self.private = self.base / "private"
        for directory in (self.remote, self.trusted, self.control, self.private):
            directory.mkdir(mode=0o700)
        _git_repo(self.remote, "base.txt", "base\n")
        subprocess.run(["git", "clone", "-q", str(self.remote), str(self.repo)], check=True)
        self.worker_head = _git(self.remote, "rev-parse", "HEAD")
        self.pull_heads[PR_NUMBER] = self.worker_head
        self._make_trusted_checkout()
        self.trusted_head = _git(self.trusted, "rev-parse", "HEAD")
        self.secret_file = self._write_secret("webhook-secret", WEBHOOK_SECRET)
        self.api_token_file = self._write_secret("api-token", API_TOKEN)
        self.status_token_file = self._write_secret("status-token", STATUS_TOKEN)
        self.config_path = self.base / "config.json"
        self.publisher_config_path = self.base / "publisher.json"
        self.config = self._write_config()
        self.publisher_config = self._write_publisher_config()

    def _restore_env(self):
        if self.old_cert is None:
            os.environ.pop("SSL_CERT_FILE", None)
        else:
            os.environ["SSL_CERT_FILE"] = self.old_cert

    def _make_trusted_checkout(self):
        runtime = self.trusted / "runtime"
        runtime.mkdir()
        scripts = {
            "run-pinned-audit.py": FAKE_WORKER.format(control_dir=str(self.control)),
            "stage-outcome-evidence.py": FAKE_STAGE,
            "publish-outcome-audit.py": FAKE_PUBLISHER.format(
                control_dir=str(self.control), status_token=STATUS_TOKEN,
                context=CONTEXT),
        }
        for name, text in scripts.items():
            path = runtime / name
            path.write_text(text, encoding="utf-8")
            path.chmod(0o700)
        subprocess.run(["git", "init", "-q", str(self.trusted)], check=True)
        _git_run(self.trusted, "config", "user.name", "test")
        _git_run(self.trusted, "config", "user.email", "test@example.invalid")
        _git_run(self.trusted, "add", "runtime")
        _git_run(self.trusted, "commit", "-qm", "trusted")

    def _commit_trusted(self, name="moved.txt"):
        (self.trusted / name).write_text("moved\n", encoding="utf-8")
        _git_run(self.trusted, "add", name)
        _git_run(self.trusted, "commit", "-qm", "move policy")
        return _git(self.trusted, "rev-parse", "HEAD")

    def _write_secret(self, name: str, value: str) -> Path:
        path = self.private / name
        path.write_text(value + "\n", encoding="utf-8")
        path.chmod(0o600)
        return path

    def _raw_config(self, **overrides):
        raw = {
            "schema_version": 1,
            "api_root": self.forgejo.api_root,
            "repositories": {REPOSITORY: {"remote": str(self.remote)}},
            "api_token_file": str(self.api_token_file),
            "webhook_secret_file": str(self.secret_file),
            "state_dir": str(self.state),
            "trusted_checkout": str(self.trusted),
            "repository_path": str(self.repo),
            "policy_revision": self.trusted_head,
            "worker": {},
            "listen": "127.0.0.1:18776",
            "webhook_path": "/",
        }
        raw.update(overrides)
        self.config_path.write_text(json.dumps(raw), encoding="utf-8")
        return raw

    def _write_config(self, **overrides):
        self._raw_config(**overrides)
        return audit_dispatch.load_config(self.config_path)

    def _write_publisher_config(self, **overrides):
        raw = {
            "schema_version": 1,
            "api_root": self.forgejo.api_root,
            "status_token_file": str(self.status_token_file),
            "policy_revision": self.trusted_head,
            "trusted_checkout": str(self.trusted),
        }
        raw.update(overrides)
        self.publisher_config_path.write_text(json.dumps(raw), encoding="utf-8")
        return audit_dispatch.load_publisher_config(self.publisher_config_path)

    def _api_route(self, method, path):
        if self.api_body is not None:
            return self.api_status, self.api_body
        prefix = f"/api/v1/repos/{REPOSITORY}/pulls/"
        if method == "GET" and path.startswith(prefix) and path[len(prefix):].isdigit():
            number = int(path[len(prefix):])
            payload = {
                "number": number, "state": "open",
                "base": {"ref": "main", "repo": {"full_name": REPOSITORY}},
                "head": {"sha": self.pull_heads.get(number, self.worker_head),
                         "repo": {"full_name": REPOSITORY}},
            }
            payload.update(self.pr_response)
            return self.api_status, payload
        return 404, {"message": "not found"}

    def _new_head(self, label: str, pr: int = PR_NUMBER) -> str:
        path = self.remote / f"{label}.txt"
        path.write_text(label + "\n", encoding="utf-8")
        _git_run(self.remote, "add", path.name)
        _git_run(self.remote, "commit", "-qm", label)
        head = _git(self.remote, "rev-parse", "HEAD")
        _git_run(self.remote, "update-ref", f"refs/pull/{pr}/head", head)
        self.pull_heads[pr] = head
        self.worker_head = head
        self.pr_response = {}
        return head

    def _signed_headers(self, body: bytes, *, event="pull_request",
                        event_type="pull_request", delivery=None,
                        secret=WEBHOOK_SECRET):
        signature = hmac.new(secret.encode(), body, hashlib.sha256).hexdigest()
        headers = {
            "Content-Type": "application/json",
            "X-Forgejo-Event": event,
            "X-Forgejo-Event-Type": event_type,
            "X-Forgejo-Signature": signature,
        }
        if delivery is not None:
            headers["X-Forgejo-Delivery"] = delivery
        return headers

    def _payload(self, *, action="opened", head=None, base="main",
                 repository=REPOSITORY, changes=None, number=PR_NUMBER):
        payload = {
            "action": action, "number": number,
            "repository": {"full_name": repository},
            "pull_request": {
                "number": number, "base": {"ref": base},
                "head": {"sha": head or self.pull_heads.get(number, self.worker_head)},
            },
        }
        if changes is not None:
            payload["changes"] = changes
        return payload

    def _delivery(self, payload, *, event="pull_request",
                  event_type="pull_request", delivery=None, secret=WEBHOOK_SECRET):
        body = json.dumps(payload, separators=(",", ":")).encode()
        headers = self._signed_headers(
            body, event=event, event_type=event_type,
            delivery=delivery or "delivery-" + hashlib.sha256(body).hexdigest()[:16],
            secret=secret)
        return headers, body

    def _admit_event(self, action="opened", head=None, event_type="pull_request",
                     delivery=None, changes=None, repository=REPOSITORY, base="main",
                     number=PR_NUMBER):
        headers, body = self._delivery(
            self._payload(action=action, head=head, base=base, repository=repository,
                          changes=changes, number=number),
            event_type=event_type, delivery=delivery)
        return audit_dispatch.process_webhook(self.config, headers, body)

    def _admit_manual(self, label="case", pr=PR_NUMBER, reason=None):
        head = self._new_head(label, pr=pr)
        decision = audit_dispatch.admit_manual(
            self.config, REPOSITORY, pr, head, reason=reason)
        self.assertEqual(decision["decision"], "admitted", decision)
        return decision["run_id"], head

    def _job(self, run_id):
        return audit_dispatch.JobStore(self.state).load_job(run_id)

    def _worker_invocations(self):
        path = self.control / "worker-invocations.jsonl"
        if not path.exists():
            return []
        return [json.loads(line) for line in path.read_text().splitlines()]

    def _publish_invocations(self):
        path = self.control / "publish-invocations.jsonl"
        if not path.exists():
            return []
        return [json.loads(line) for line in path.read_text().splitlines()]

    def test_signature_event_and_payload_guards_reject_before_admission(self):
        headers, body = self._delivery(self._payload(), secret="wrong-secret")
        with self.assertRaises(audit_dispatch.WebhookSignatureError):
            audit_dispatch.process_webhook(self.config, headers, body)
        self.assertEqual(self.forgejo.requests, [])

        for event, event_type in (("push", "push"), ("create", "create"),
                                  ("pull_request", "pull_request_comment")):
            headers, body = self._delivery(
                self._payload(), event=event, event_type=event_type)
            decision = audit_dispatch.process_webhook(self.config, headers, body)
            self.assertEqual(decision["decision"], "ineligible", decision)
        self.assertEqual(self.forgejo.requests, [])
        self.assertEqual(list((self.state / "jobs").glob("*.json")), [])

        headers, body = self._delivery(self._payload(action="closed"))
        decision = audit_dispatch.process_webhook(self.config, headers, body)
        self.assertEqual(decision["decision"], "ineligible", decision)
        self.assertEqual(self.forgejo.requests, [])

        headers = self._signed_headers(b"{not-json", delivery="bad-json")
        with self.assertRaises(audit_dispatch.WebhookRequestError):
            audit_dispatch.process_webhook(self.config, headers, b"{not-json")

        payload = self._payload()
        payload["pull_request"]["head"]["sha"] = "not-a-sha"
        headers, body = self._delivery(payload)
        decision = audit_dispatch.process_webhook(self.config, headers, body)
        self.assertEqual(decision["decision"], "rejected", decision)
        self.assertEqual(self.forgejo.requests, [])

    def test_eligible_actions_admit_without_prefetch_and_record_metadata(self):
        actions = [
            ("opened", "pull_request"),
            ("reopened", "pull_request"),
            ("synchronized", "pull_request_sync"),
            ("synchronize", "pull_request"),
            ("edited", "pull_request"),
        ]
        _git_check = lambda head: subprocess.run(
            ["git", "-C", str(self.repo), "cat-file", "-e", f"{head}^{{commit}}"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False).returncode == 0
        run_ids = set()
        for index, (action, event_type) in enumerate(actions):
            head = self._new_head(f"action-{index}")
            self.assertFalse(_git_check(head))
            changes = {"ref": {"from": "main"}} if action == "edited" else None
            decision = self._admit_event(
                action=action, head=head, event_type=event_type,
                delivery=f"delivery-{index}", changes=changes)
            self.assertEqual(decision["decision"], "admitted", decision)
            self.assertEqual(decision["head"], head)
            self.assertNotIn(decision["run_id"], run_ids)
            run_ids.add(decision["run_id"])
            job = self._job(decision["run_id"])
            self.assertEqual(job["state"], "queued")
            self.assertEqual(job["head"], head)
            self.assertIsNone(job["resolved_head"])
            self.assertEqual(job["policy_revision"], self.trusted_head)
            self.assertEqual(job["request"]["action"], action)
            self.assertEqual(job["request"]["event_head"], head)
            self.assertEqual(job["request"]["delivery_id"], f"delivery-{index}")
            if action == "edited":
                self.assertTrue(job["request"]["changes_ref_present"])
                self.assertEqual(job["request"]["changes_ref_from"], "main")
            self.assertEqual(len(self.forgejo.requests), index + 1)
            self.assertTrue(all(
                request[2].get("Authorization") == f"token {API_TOKEN}"
                for request in self.forgejo.requests))

    def test_retarget_uses_changes_ref_presence_and_live_api(self):
        head = self._new_head("retarget")
        self.pr_response = {"base": {"ref": "main"}}
        decision = self._admit_event(
            action="edited", head=head, base="main", delivery="body-edit")
        self.assertEqual(decision["decision"], "ineligible", decision)
        self.assertIn("base ref", decision["reason"])
        self.assertEqual(self.forgejo.requests, [])

        self.pr_response = {"base": {"ref": "other"}}
        decision = self._admit_event(action="opened", head=head, base="other",
                                     delivery="retarget-open")
        self.assertEqual(decision["decision"], "ineligible", decision)
        self.assertEqual(list((self.state / "jobs").glob("*.json")), [])

        self.pr_response = {"base": {"ref": "other"}}
        decision = self._admit_event(
            action="edited", head=head, base="main",
            changes={"ref": {"from": "main"}}, delivery="retarget-edited-old-api")
        self.assertEqual(decision["decision"], "ineligible", decision)

        self.pr_response = {"base": {"ref": "main"}}
        decision = self._admit_event(
            action="edited", head=head, base="main",
            changes={"ref": {"from": "main"}}, delivery="retarget-edited")
        self.assertEqual(decision["decision"], "admitted", decision)
        job = self._job(decision["run_id"])
        self.assertEqual(job["request"]["action"], "edited")
        self.assertEqual(job["request"]["payload_base"], "main")
        self.assertTrue(job["request"]["changes_ref_present"])
        self.assertEqual(job["request"]["changes_ref_from"], "main")

    def test_closed_stale_base_repository_and_fork_are_rejected(self):
        head = self._new_head("reject")
        for delivery, mutation in (
            ("closed", {"state": "closed"}),
            ("stale", {"head": {"sha": "b" * 40}}),
            ("other-base", {"base": {"ref": "develop"}}),
            ("fork", {"head": {"sha": head, "repo": {"full_name": "external/repo"}}}),
            ("base-repo", {"base": {"ref": "main", "repo": {"full_name": "other/repo"}}}),
            ("wrong-number", {"number": 65}),
        ):
            self.pr_response = mutation
            self.assertEqual(self._admit_event(head=head, delivery=delivery)["decision"],
                             "ineligible", delivery)
        self.pr_response = {}
        requests_before = len(self.forgejo.requests)
        decision = self._admit_event(head=head, repository=OTHER_REPOSITORY,
                                     delivery="other-repo")
        self.assertEqual(decision["decision"], "ineligible")
        self.assertEqual(len(self.forgejo.requests), requests_before)
        self.assertEqual(list((self.state / "jobs").glob("*.json")), [])

    def test_duplicate_delivery_and_same_head_avoid_duplicate_jobs(self):
        first = self._admit_event(delivery="same-delivery")
        self.assertEqual(first["decision"], "admitted")
        run_id = first["run_id"]
        requests = len(self.forgejo.requests)
        replay = self._admit_event(delivery="same-delivery")
        self.assertEqual(replay["decision"], "duplicate", replay)
        self.assertEqual(replay["run_id"], run_id)
        self.assertEqual(len(self.forgejo.requests), requests)
        other = self._admit_event(delivery="different-delivery")
        self.assertEqual(other["decision"], "duplicate", other)
        self.assertEqual(other["run_id"], run_id)
        self.assertEqual(len(list((self.state / "jobs").glob("*.json"))), 1)

        new_head = self._new_head("updated")
        updated = self._admit_event(
            action="synchronized", head=new_head,
            event_type="pull_request_sync", delivery="head-update")
        self.assertEqual(updated["decision"], "admitted", updated)
        self.assertNotEqual(updated["run_id"], run_id)
        self.assertEqual(len(list((self.state / "jobs").glob("*.json"))), 2)

    def test_manual_admission_repeats_api_checks_and_records_source(self):
        head = self._new_head("manual")
        self.pr_response = {"head": {"sha": "c" * 40}}
        decision = audit_dispatch.admit_manual(self.config, REPOSITORY, PR_NUMBER, head)
        self.assertEqual(decision["decision"], "ineligible")
        self.assertEqual(list((self.state / "jobs").glob("*.json")), [])
        self.pr_response = {"state": "closed"}
        decision = audit_dispatch.admit_manual(self.config, REPOSITORY, PR_NUMBER, head)
        self.assertEqual(decision["decision"], "ineligible")
        self.pr_response = {}
        decision = audit_dispatch.admit_manual(
            self.config, REPOSITORY, PR_NUMBER, head, reason="missed webhook")
        self.assertEqual(decision["decision"], "admitted", decision)
        job = self._job(decision["run_id"])
        self.assertEqual(job["request"]["source"], "manual")
        self.assertEqual(job["request"]["action"], "manual")
        self.assertEqual(job["request"]["reason"], "missed webhook")
        duplicate = audit_dispatch.admit_manual(self.config, REPOSITORY, PR_NUMBER, head)
        self.assertEqual(duplicate["decision"], "duplicate")
        self.assertEqual(duplicate["run_id"], decision["run_id"])
        self.api_status, self.api_body = 503, b"{}"
        with self.assertRaises(audit_dispatch.AdmissionBlockedError):
            audit_dispatch.admit_manual(self.config, REPOSITORY, PR_NUMBER, head)

    def test_policy_revision_and_credential_config_are_required(self):
        raw = self._raw_config()
        raw.pop("policy_revision")
        self.config_path.write_text(json.dumps(raw), encoding="utf-8")
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.load_config(self.config_path)
        raw = self._raw_config(policy_revision="f" * 40)
        config = audit_dispatch.load_config(self.config_path)
        head = self._new_head("policy-mismatch")
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.admit_manual(config, REPOSITORY, PR_NUMBER, head)
        self.assertEqual(list((self.state / "jobs").glob("*.json")), [])
        raw = self._raw_config(status_token_file=str(self.status_token_file))
        self.config_path.write_text(json.dumps(raw), encoding="utf-8")
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.load_config(self.config_path)
        raw = self._raw_config()
        raw["repositories"] = {REPOSITORY: {"remote": ""}}
        self.config_path.write_text(json.dumps(raw), encoding="utf-8")
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.load_config(self.config_path)

    def test_trusted_fetch_and_live_pr_are_checked_before_building(self):
        # Unseen head is admitted without external prefetch, then fetched before build.
        run_id, head = self._admit_manual("fetch-ok")
        job = audit_dispatch.run_job(self.config, run_id)
        self.assertEqual(job["state"], "ready", job)
        attempt = job["attempts"][0]
        self.assertEqual(attempt["checked_out_head"], head)
        self.assertEqual(job["resolved_head"], head)
        self.assertEqual(_git(self.repo, "cat-file", "-t", f"{head}^{{commit}}"), "commit")
        self.assertEqual(self._worker_invocations()[0]["argv"][
            self._worker_invocations()[0]["argv"].index("--head") + 1], head)

        # Fetched object mismatch prevents building.
        stale_id, stale_head = self._admit_manual("fetch-wrong")
        wrong = self._new_head("wrong-object")
        _git_run(self.remote, "update-ref", f"refs/pull/{PR_NUMBER}/head", wrong)
        self.pull_heads[PR_NUMBER] = stale_head
        invocations = len(self._worker_invocations())
        stale = audit_dispatch.run_job(self.config, stale_id)
        self.assertEqual(stale["state"], "stale", stale)
        self.assertEqual(stale["attempts"][0]["status"], "stale")
        self.assertEqual(len(self._worker_invocations()), invocations)
        self.assertIsNone(stale["attempts"][0]["worker"])
        self.assertIn("fetched canonical", stale["attempts"][0]["error"])

        # Live PR state mismatch after fetch prevents building.
        live_id, live_head = self._admit_manual("fetch-live")
        self.pr_response = {"head": {"sha": "d" * 40}}
        live = audit_dispatch.run_job(self.config, live_id)
        self.assertEqual(live["state"], "stale", live)
        self.assertEqual(len(self._worker_invocations()), invocations)
        self.pr_response = {}

        # Trusted policy revision is checked again at execution.
        policy_id, _ = self._admit_manual("fetch-policy")
        new_trusted = self._commit_trusted()
        self.assertNotEqual(new_trusted, self.trusted_head)
        policy = audit_dispatch.run_job(self.config, policy_id)
        self.assertEqual(policy["state"], "policy_failed", policy)
        self.assertEqual(len(self._worker_invocations()), invocations)
        _git_run(self.trusted, "reset", "--hard", self.trusted_head)
        (self.trusted / "moved.txt").unlink(missing_ok=True)

    def test_automatic_serial_consumer_runs_queued_jobs_independently(self):
        first_id, first_head = self._admit_manual("queue-one", pr=PR_NUMBER)
        second_id, second_head = self._admit_manual("queue-two", pr=PULL_NUMBER)
        recovered = audit_dispatch.consume_jobs(self.config, once=True)
        self.assertEqual(recovered, [])
        for run_id, head in ((first_id, first_head), (second_id, second_head)):
            job = self._job(run_id)
            self.assertEqual(job["state"], "ready", job)
            self.assertEqual(job["resolved_head"], head)
            self.assertEqual(job["attempts"][0]["checked_out_head"], head)
        invocations = self._worker_invocations()
        self.assertEqual(len(invocations), 2)
        self.assertEqual(len(self._publish_invocations()), 0)
        with self.assertRaises(audit_dispatch.JobBusyError):
            with audit_dispatch.JobStore(self.state).consumer_lock():
                audit_dispatch.consume_jobs(self.config, once=True)

    def test_interrupted_running_attempts_recover_and_retry_without_duplicates(self):
        run_id, head = self._admit_manual("interrupted")
        store = audit_dispatch.JobStore(self.state)
        job = store.load_job(run_id)
        job["state"] = "running"
        job["attempts"].append({
            "attempt": 1, "run_id": run_id, "started_at": audit_dispatch._now(),
            "finished_at": None, "status": "running",
            "private_output": str(self.state / "private" / run_id / "attempt-1"),
            "checked_out_head": None, "worker": None, "archive": None,
            "archive_sha256": None, "receipt": None, "validation": None,
            "publish_attempts": [],
        })
        with store.locked():
            store.save_job(job)
        recovered = audit_dispatch.recover_interrupted_jobs(store)
        self.assertEqual(recovered, [run_id])
        interrupted = store.load_job(run_id)
        self.assertEqual(interrupted["state"], "interrupted")
        self.assertEqual(interrupted["attempts"][0]["status"], "interrupted")
        self.assertIn("interrupted", interrupted["attempts"][0]["error"])
        self.assertEqual(len(self._worker_invocations()), 0)

        # A live job lock prevents duplicate worker execution.
        with store.job_lock(run_id):
            with self.assertRaises(audit_dispatch.JobBusyError):
                audit_dispatch.retry_job(self.config, run_id)
            with self.assertRaises(audit_dispatch.JobBusyError):
                audit_dispatch.run_job(self.config, run_id)
        retried = audit_dispatch.retry_job(self.config, run_id)
        self.assertEqual(retried["state"], "queued")
        self.assertEqual(len(retried["attempts"]), 1)
        audit_dispatch.consume_jobs(self.config, once=True)
        final = store.load_job(run_id)
        self.assertEqual(final["state"], "ready", final)
        self.assertEqual(len(final["attempts"]), 2)
        self.assertEqual(final["attempts"][0]["status"], "interrupted")
        self.assertEqual(final["attempts"][1]["status"], "ready")
        self.assertEqual(final["attempts"][1]["checked_out_head"], head)
        self.assertEqual(len(self._worker_invocations()), 1)

    def test_webhook_server_health_signature_and_duplicate_responses(self):
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        server = audit_dispatch.create_webhook_server(
            self.config, listen=f"127.0.0.1:{port}")
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(self._stop_server, server, thread)

        def request(method, path, body=None, headers=None):
            connection = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
            try:
                connection.request(method, path, body=body, headers=headers or {})
                response = connection.getresponse()
                return response.status, json.loads(response.read() or b"null")
            finally:
                connection.close()

        self.assertEqual(request("GET", "/health"), (204, None))
        self.assertEqual(request("GET", "/else")[0], 404)
        self.assertEqual(request("POST", "/", body=b"{}")[0], 400)
        headers, body = self._delivery(self._payload(), delivery="http-delivery")
        headers.pop("Content-Type")
        self.assertEqual(request("POST", "/other", body=body, headers=headers)[0], 404)
        bad_headers = dict(headers, **{"Content-Type": "text/plain"})
        self.assertEqual(request("POST", "/", body=body, headers=bad_headers)[0], 400)
        headers["Content-Type"] = "application/json"
        headers["X-Forgejo-Signature"] = "0" * 64
        self.assertEqual(request("POST", "/", body=body, headers=headers)[0], 401)
        headers, body = self._delivery(self._payload(), delivery="http-admit")
        status, payload = request("POST", "/", body=body, headers=headers)
        self.assertEqual(status, 202, payload)
        self.assertEqual(payload["decision"], "admitted")
        run_id = payload["run_id"]
        status, payload = request("POST", "/", body=body, headers=headers)
        self.assertEqual(status, 200, payload)
        self.assertEqual(payload["decision"], "duplicate")
        self.assertEqual(payload["run_id"], run_id)
        push_headers, push_body = self._delivery(
            self._payload(), event="push", event_type="push", delivery="http-push")
        status, payload = request("POST", "/", body=push_body, headers=push_headers)
        self.assertEqual(status, 200)
        self.assertEqual(payload["decision"], "ineligible")

    def _stop_server(self, server, thread):
        server.shutdown()
        server.server_close()
        thread.join(timeout=5)

    def test_run_connects_worker_staging_validation_and_scrubs_token(self):
        run_id, head = self._admit_manual("run-connect")
        job = audit_dispatch.run_job(
            self.config, run_id,
            env=dict(os.environ, GALACTIC_CHAOS_STATUS_TOKEN=STATUS_TOKEN))
        self.assertEqual(job["state"], "ready", job)
        attempt = job["attempts"][0]
        self.assertEqual(attempt["status"], "ready")
        self.assertEqual(attempt["worker"]["status"], "passed")
        self.assertEqual(attempt["checked_out_head"], head)
        self.assertEqual(attempt["validation"], {"ok": True, "exit_code": 0, "error": None})
        self.assertEqual(attempt["publish_attempts"], [])
        archive, receipt = Path(attempt["archive"]), Path(attempt["receipt"])
        self.assertTrue(archive.is_file() and receipt.is_file())
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),
                         attempt["archive_sha256"])
        receipt_data = json.loads(receipt.read_text())
        self.assertEqual(receipt_data["head"], head)
        self.assertEqual(receipt_data["run_id"], run_id)
        self.assertEqual(receipt_data["repository"], REPOSITORY)
        self.assertEqual(receipt_data["pr"], PR_NUMBER)
        self.assertEqual(receipt_data["archive_sha256"], attempt["archive_sha256"])
        self.assertFalse(self._worker_invocations()[0]["token_present"])
        self.assertEqual(len(self._publish_invocations()), 0)
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.run_job(self.config, run_id)
        self.assertEqual(len(self._job(run_id)["attempts"]), 1)

    def test_retry_preserves_failed_attempt_records(self):
        run_id, _ = self._admit_manual("run-retry")
        (self.control / "worker_mode").write_text("fail\n")
        failed = audit_dispatch.run_job(self.config, run_id)
        self.assertEqual(failed["state"], "worker_failed")
        self.assertEqual(failed["attempts"][0]["worker"]["exit_code"], 7)
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.run_job(self.config, run_id)
        retried = audit_dispatch.retry_job(self.config, run_id)
        self.assertEqual(retried["state"], "queued")
        self.assertEqual(len(retried["attempts"]), 1)
        (self.control / "worker_mode").write_text("pass\n")
        passed = audit_dispatch.run_job(self.config, run_id)
        self.assertEqual(passed["state"], "ready", passed)
        self.assertEqual(len(passed["attempts"]), 2)
        self.assertEqual(passed["attempts"][0]["status"], "worker_failed")
        self.assertEqual(passed["attempts"][1]["status"], "ready")
        self.assertNotEqual(passed["attempts"][0]["archive"],
                            passed["attempts"][1]["archive"])

    def test_bad_worker_receipt_fails_closed_without_staging(self):
        run_id, _ = self._admit_manual("bad-receipt")
        (self.control / "worker_mode").write_text("bad_receipt\n")
        job = audit_dispatch.run_job(self.config, run_id)
        self.assertEqual(job["state"], "worker_failed")
        self.assertIn("worker receipt", job["attempts"][0]["worker"]["error"])
        self.assertIsNone(job["attempts"][0]["archive"])

    def test_publish_requires_inspection_policy_and_separate_publisher_config(self):
        run_id, head = self._admit_manual("publish")
        job = audit_dispatch.run_job(self.config, run_id)
        self.assertEqual(job["state"], "ready")
        attempt = job["attempts"][0]
        archive_sha, archive = attempt["archive_sha256"], Path(attempt["archive"])
        url = "https://homecloud.nachotek.com/review/PR-64/evidence.zip"
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.publish_job(
                self.config, self.publisher_config, run_id, url)
        self.assertEqual(len(self._publish_invocations()), 0)

        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.inspect_job(
                self.config, run_id, "0" * 64, "operator", "wrong digest")
        inspected = audit_dispatch.inspect_job(
            self.config, run_id, archive_sha, "operator", "inspected sanitized bundle")
        self.assertEqual(inspected["inspections"][0]["archive_sha256"], archive_sha)

        original = archive.read_bytes()
        archive.write_bytes(original + b"tampered")
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.publish_job(
                self.config, self.publisher_config, run_id, url)
        self.assertEqual(len(self._publish_invocations()), 0)
        archive.write_bytes(original)

        mismatched = audit_dispatch.load_publisher_config(self.publisher_config_path)
        mismatched["api_root"] = "https://other.invalid/api/v1"
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.publish_job(self.config, mismatched, run_id, url)
        self.assertEqual(len(self._publish_invocations()), 0)
        mismatched = audit_dispatch.load_publisher_config(self.publisher_config_path)
        mismatched["policy_revision"] = "e" * 40
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.publish_job(self.config, mismatched, run_id, url)
        self.assertEqual(len(self._publish_invocations()), 0)

        (self.control / "publish_mode").write_text("fail\n")
        env = dict(os.environ, GALACTIC_CHAOS_STATUS_TOKEN="wrong-parent-token")
        failed = audit_dispatch.publish_job(
            self.config, self.publisher_config, run_id, url, env=env)
        self.assertEqual(failed["state"], "publish_failed")
        self.assertEqual(failed["attempts"][0]["publish_attempts"][0]["error"],
                         "synthetic publish failure")
        (self.control / "publish_mode").write_text("pass\n")
        published = audit_dispatch.publish_job(
            self.config, self.publisher_config, run_id, url, env=env)
        self.assertEqual(published["state"], "published", published)
        self.assertEqual(len(published["attempts"][0]["publish_attempts"]), 2)
        result = published["published"]
        self.assertEqual(result["sha"], head)
        self.assertEqual(result["context"], CONTEXT)
        self.assertEqual(result["status"], "success")
        self.assertEqual(result["target_url"], url)
        invocations = self._publish_invocations()
        self.assertEqual(len(invocations), 2)
        for invocation in invocations:
            self.assertEqual(invocation["token"], STATUS_TOKEN)
            self.assertNotIn("GALACTIC_CHAOS_STATUS_TOKEN", " ".join(invocation["argv"]))
        job_text = (self.state / "jobs" / f"{run_id}.json").read_text()
        self.assertNotIn(STATUS_TOKEN, job_text)
        self.assertNotIn(WEBHOOK_SECRET, job_text)
        self.assertNotIn(API_TOKEN, job_text)
        config_text = self.config_path.read_text()
        self.assertNotIn(STATUS_TOKEN, config_text)
        self.assertNotIn("status_token_file", config_text)

        # Policy revision is checked again at publication.
        self._commit_trusted("publish-policy.txt")
        with self.assertRaises(audit_dispatch.AuditDispatchError):
            audit_dispatch.publish_job(
                self.config, self.publisher_config, run_id, url)
        self.assertEqual(len(self._publish_invocations()), 2)

    def test_publish_requires_the_writable_job_lock_and_state(self):
        run_id, _ = self._admit_manual("publish-lock")
        job = audit_dispatch.run_job(self.config, run_id)
        self.assertEqual(job["state"], "ready")
        attempt = job["attempts"][0]
        store = audit_dispatch.JobStore(self.state)
        self.assertEqual(stat.S_IMODE(store.root.stat().st_mode), 0o700)
        url = "https://homecloud.nachotek.com/review/PR-64/lock.zip"
        audit_dispatch.inspect_job(
            self.config, run_id, attempt["archive_sha256"], "operator",
            "inspected before lock check")
        with store.job_lock(run_id):
            with self.assertRaises(audit_dispatch.JobBusyError):
                audit_dispatch.publish_job(
                    self.config, self.publisher_config, run_id, url)
        self.assertEqual(len(self._publish_invocations()), 0)
        published = audit_dispatch.publish_job(
            self.config, self.publisher_config, run_id, url)
        self.assertEqual(published["state"], "published")
        self.assertEqual(len(self._publish_invocations()), 1)

    def test_cli_manual_consume_inspect_and_publish_flow(self):
        head = self._new_head("cli-flow")
        script = RUNTIME / "dispatch-pr-audit.py"

        def run_cli(*args):
            result = subprocess.run(
                [sys.executable, str(script), *args],
                stdin=subprocess.DEVNULL, capture_output=True, text=True,
                env=os.environ, timeout=60, check=False)
            self.assertNotIn("Traceback", result.stdout + result.stderr)
            return result

        manual = run_cli(
            "manual", "--config", str(self.config_path), "--repository", REPOSITORY,
            "--pr", str(PR_NUMBER), "--head", head, "--reason", "cli check")
        self.assertEqual(manual.returncode, 0, manual.stderr)
        decision = json.loads(manual.stdout)
        self.assertEqual(decision["decision"], "admitted")
        run_id = decision["run_id"]
        consumed = run_cli("consume", "--config", str(self.config_path), "--once")
        self.assertEqual(consumed.returncode, 0, consumed.stderr)
        job = self._job(run_id)
        self.assertEqual(job["state"], "ready")
        archive_sha = job["attempts"][0]["archive_sha256"]
        inspected = run_cli(
            "inspect", "--config", str(self.config_path), "--run-id", run_id,
            "--archive-sha256", archive_sha, "--reviewer", "operator",
            "--note", "cli inspected")
        self.assertEqual(inspected.returncode, 0, inspected.stderr)
        url = "https://homecloud.nachotek.com/review/PR-64/cli.zip"
        publish = run_cli(
            "publish", "--config", str(self.config_path),
            "--publisher-config", str(self.publisher_config_path),
            "--run-id", run_id, "--evidence-url", url)
        self.assertEqual(publish.returncode, 0, publish.stderr)
        result = json.loads(publish.stdout)
        self.assertEqual((result["sha"], result["context"], result["target_url"]),
                         (head, CONTEXT, url))
        shown = run_cli("show", "--config", str(self.config_path), "--run-id", run_id)
        shown_job = json.loads(shown.stdout)
        self.assertEqual(shown_job["state"], "published")
        self.assertEqual(shown_job["attempts"][-1]["archive"],
                         job["attempts"][-1]["archive"])
        listed = run_cli("list", "--config", str(self.config_path))
        self.assertEqual(json.loads(listed.stdout)[0]["run_id"], run_id)
        missing = run_cli("show", "--config", str(self.config_path), "--run-id", "missing")
        self.assertEqual(missing.returncode, 1)


if __name__ == "__main__":
    unittest.main()
