"""Focused seam tests for the trusted full-audit status publisher."""

from __future__ import annotations

import hashlib
import http.server
import json
import os
import ssl
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from urllib.parse import urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "runtime"))
import audit_forgejo

REPOSITORY = "NachoTek/galactic-chaos"
PR_NUMBER = 64
SHA = "a" * 40
TOKEN = "forgejo-write-token-0123456789abcdef"
ARCHIVE = b"sanitized full-audit evidence archive\n"
DIGEST = hashlib.sha256(ARCHIVE).hexdigest()
CONTEXT = "outcome-verification/full-audit"


class _Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *args):
        pass

    def _handle(self):
        path = urlsplit(self.path).path
        length = int(self.headers.get("Content-Length", "0") or "0")
        body = self.rfile.read(length) if length else b""
        self.server.requests.append((self.command, path, self.headers))
        self.server.events.append(
            (self.server.label, self.command, path, dict(self.headers), body)
        )
        status, headers, payload = self.server.route(self.command, path, body)
        if callable(payload):
            payload(self)
            return
        self.send_response(status)
        self.send_header("Content-Length", str(len(payload)))
        for key, value in (headers or {}).items():
            self.send_header(key, value)
        self.end_headers()
        if payload:
            self.wfile.write(payload)

    do_GET = _handle
    do_POST = _handle


class _Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, label, events, route, ssl_context):
        super().__init__(("127.0.0.1", 0), _Handler)
        self.label = label
        self.events = events
        self.route = route
        self.requests = []
        self.ssl_context = ssl_context
        self.thread = threading.Thread(target=self.serve_forever, daemon=True)
        self.thread.start()

    def get_request(self):
        sock, address = super().get_request()
        return self.ssl_context.wrap_socket(sock, server_side=True), address

    def handle_error(self, request, client_address):
        pass

    @property
    def root(self):
        return f"https://127.0.0.1:{self.server_address[1]}"

    def close(self):
        self.shutdown()
        self.server_close()
        self.thread.join(timeout=5)


def _certificate():
    directory = tempfile.TemporaryDirectory(prefix="audit-forgejo-test-")
    cert, key = Path(directory.name) / "cert.pem", Path(directory.name) / "key.pem"
    subprocess.run(
        [
            "openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-days", "2", "-subj", "/CN=127.0.0.1",
            "-addext", "subjectAltName=IP:127.0.0.1",
            "-keyout", str(key), "-out", str(cert),
        ],
        check=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        timeout=60,
    )
    return directory, cert, key


class PublisherSeamTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tempdir, cert, key = _certificate()
        cls.ssl_context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        cls.ssl_context.load_cert_chain(str(cert), str(key))

    @classmethod
    def tearDownClass(cls):
        cls.tempdir.cleanup()

    def setUp(self):
        self.old_cert_file = os.environ.get("SSL_CERT_FILE")
        os.environ["SSL_CERT_FILE"] = str(Path(self.tempdir.name) / "cert.pem")
        self.addCleanup(self._restore)
        self.events = []
        self.evidence_config = {"body": ARCHIVE}
        self.forgejo_config = {}
        self.evidence = _Server(
            "evidence", self.events, self._evidence_route, self.ssl_context
        )
        self.addCleanup(self.evidence.close)
        self.forgejo = _Server(
            "forgejo", self.events, self._forgejo_route, self.ssl_context
        )
        self.addCleanup(self.forgejo.close)

        self.evidence_url = f"{self.evidence.root}/review/run/evidence.zip"
        self.posted = {
            "id": 77,
            "sha": SHA,
            "status": "success",
            "context": CONTEXT,
            "description": audit_forgejo.STATUS_DESCRIPTION,
            "target_url": self.evidence_url,
        }
        self.pr_response = {
            "number": PR_NUMBER,
            "state": "open",
            "base": {"ref": "main"},
            "head": {"sha": SHA},
        }
        self.statuses_response = [self.posted]

    def _restore(self):
        if self.old_cert_file is None:
            os.environ.pop("SSL_CERT_FILE", None)
        else:
            os.environ["SSL_CERT_FILE"] = self.old_cert_file

    def _evidence_route(self, method, path, body):
        config = self.evidence_config
        if path in config.get("redirects", {}):
            return 302, {"Location": config["redirects"][path]}, b""
        if "stream_body" in config:
            return 200, {}, lambda handler: handler.wfile.write(config["stream_body"])
        return 200, {}, config["body"]

    def _forgejo_route(self, method, path, body):
        config = self.forgejo_config
        if method == "GET" and path.endswith(f"/pulls/{PR_NUMBER}"):
            if "pr_raw" in config:
                return config.get("pr_status", 200), {}, config["pr_raw"]
            if "pr_redirect" in config:
                return 302, {"Location": config["pr_redirect"]}, b""
            return config.get("pr_status", 200), {}, json.dumps(
                self.pr_response
            ).encode()
        if method == "POST" and path.endswith(f"/statuses/{SHA}"):
            return config.get("post_status", 201), {}, json.dumps(
                self.posted
            ).encode()
        if method == "GET" and path.endswith(f"/commits/{SHA}/statuses"):
            if "statuses_raw" in config:
                return config.get("statuses_status", 200), {}, config["statuses_raw"]
            return config.get("statuses_status", 200), {}, json.dumps(
                config.get("statuses", self.statuses_response)
            ).encode()
        return 404, {}, b"{}"

    @property
    def api_root(self):
        return f"{self.forgejo.root}/api/v1"

    def publish(self, **overrides):
        arguments = {
            "api_root": self.api_root,
            "repository": REPOSITORY,
            "pr_number": PR_NUMBER,
            "tested_sha": SHA,
            "evidence_url": self.evidence_url,
            "expected_sha256": DIGEST,
            "write_token": TOKEN,
        }
        arguments.update(overrides)
        return audit_forgejo.publish_full_audit_success(**arguments)

    def test_success_checks_evidence_pr_post_and_exact_id_readback(self):
        result = self.publish()
        self.assertEqual(
            result,
            {
                "id": 77,
                "sha": SHA,
                "context": CONTEXT,
                "status": "success",
                "target_url": self.evidence_url,
            },
        )
        self.assertEqual(
            [(event[0], event[1], event[2]) for event in self.events],
            [
                ("evidence", "GET", "/review/run/evidence.zip"),
                ("forgejo", "GET", f"/api/v1/repos/{REPOSITORY}/pulls/{PR_NUMBER}"),
                ("forgejo", "POST", f"/api/v1/repos/{REPOSITORY}/statuses/{SHA}"),
                (
                    "forgejo",
                    "GET",
                    f"/api/v1/repos/{REPOSITORY}/commits/{SHA}/statuses",
                ),
            ],
        )
        evidence_headers = {
            key.lower(): value for key, value in self.events[0][3].items()
        }
        for header in ("authorization", "cookie", "proxy-authorization"):
            self.assertNotIn(header, evidence_headers)
        self.assertNotIn(TOKEN, json.dumps(evidence_headers))
        for event in self.events[1:]:
            self.assertEqual(event[3].get("Authorization"), f"token {TOKEN}")
        posted = json.loads(self.events[2][4].decode())
        self.assertEqual(
            posted,
            {
                "state": "success",
                "context": CONTEXT,
                "description": audit_forgejo.STATUS_DESCRIPTION,
                "target_url": self.evidence_url,
            },
        )

    def test_rejects_closed_retargeted_or_stale_pr_without_posting(self):
        mutations = [
            lambda pr: pr.update({"state": "closed"}),
            lambda pr: pr["base"].update({"ref": "develop"}),
            lambda pr: pr["head"].update({"sha": "b" * 40}),
            lambda pr: pr.pop("head"),
        ]
        for mutate in mutations:
            with self.subTest(mutate=mutate):
                self.events.clear()
                self.pr_response = {
                    "number": PR_NUMBER,
                    "state": "open",
                    "base": {"ref": "main"},
                    "head": {"sha": SHA},
                }
                mutate(self.pr_response)
                with self.assertRaises(audit_forgejo.AuditPublishError) as caught:
                    self.publish()
                self.assertNotIn(TOKEN, str(caught.exception))
                self.assertFalse(
                    any(event[1] == "POST" for event in self.events)
                )

    def test_rejects_digest_mismatch_and_unbounded_evidence_before_api(self):
        self.evidence_config["body"] = b"tampered"
        with self.assertRaises(audit_forgejo.AuditPublishError):
            self.publish()
        self.assertEqual([event for event in self.events if event[0] == "forgejo"], [])

        self.events.clear()
        self.evidence_config["body"] = ARCHIVE
        self.evidence_config["stream_body"] = b"x" * 64
        original = audit_forgejo.MAX_EVIDENCE_BYTES
        audit_forgejo.MAX_EVIDENCE_BYTES = 32
        self.addCleanup(setattr, audit_forgejo, "MAX_EVIDENCE_BYTES", original)
        with self.assertRaises(audit_forgejo.AuditPublishError):
            self.publish()
        self.assertEqual(self.events[0][0], "evidence")
        self.assertEqual([event for event in self.events if event[0] == "forgejo"], [])

    def test_same_origin_evidence_redirect_is_anonymous(self):
        self.evidence_config["redirects"] = {
            "/review/run/evidence.zip": "/blob/run.zip"
        }
        self.publish()
        evidence = [event for event in self.events if event[0] == "evidence"]
        self.assertEqual(
            [event[2] for event in evidence],
            ["/review/run/evidence.zip", "/blob/run.zip"],
        )
        for event in evidence:
            headers = {key.lower() for key in event[3]}
            self.assertNotIn("authorization", headers)

    def test_rejects_api_redirect_and_cross_origin_evidence_redirect(self):
        self.forgejo_config["pr_redirect"] = f"{self.evidence.root}/steal"
        with self.assertRaises(audit_forgejo.AuditPublishError) as caught:
            self.publish()
        self.assertNotIn(TOKEN, str(caught.exception))
        self.assertFalse(any(event[2] == "/steal" for event in self.events))

        self.events.clear()
        self.forgejo_config.clear()
        self.evidence_config["redirects"] = {
            "/review/run/evidence.zip": "https://example.invalid/archive.zip"
        }
        with self.assertRaises(audit_forgejo.AuditPublishError):
            self.publish()
        self.assertEqual(
            [event[0] for event in self.events], ["evidence"]
        )

    def test_requires_exact_posted_id_status_and_target_in_readback(self):
        old_success = dict(self.posted, id=76)
        cases = [
            {"statuses": [old_success]},
            {"statuses": [dict(self.posted, status="failure")]},
            {"statuses": [dict(self.posted, target_url="https://other.invalid/x")]},
            {"post_status": 200, "statuses": [self.posted]},
            {"statuses_raw": b"not json"},
        ]
        for config in cases:
            with self.subTest(config=config):
                self.events.clear()
                self.forgejo_config = dict(config)
                with self.assertRaises(audit_forgejo.AuditPublishError):
                    self.publish()

    def test_rejects_invalid_inputs_before_any_request(self):
        cases = [
            {"api_root": "http://127.0.0.1/api/v1"},
            {"api_root": "https://user:pass@127.0.0.1/api/v1"},
            {"api_root": "https://127.0.0.1/api/v1?x=1"},
            {"repository": "owner/../repo"},
            {"pr_number": True},
            {"pr_number": 0},
            {"tested_sha": "abc1234"},
            {"tested_sha": "A" * 40},
            {"evidence_url": "http://127.0.0.1/evidence.zip"},
            {"evidence_url": "https://user:pass@127.0.0.1/evidence.zip"},
            {"evidence_url": "https://127.0.0.1/evidence.zip#frag"},
            {"expected_sha256": "0" * 63},
            {"expected_sha256": "g" * 64},
            {"write_token": ""},
            {"write_token": "token\r\nInjected: yes"},
            {"write_token": "token with space"},
        ]
        for overrides in cases:
            with self.subTest(overrides=overrides):
                with self.assertRaises(audit_forgejo.AuditPublishError) as caught:
                    self.publish(**overrides)
                self.assertNotIn(TOKEN, str(caught.exception))
                self.assertEqual(self.events, [])

    def test_has_no_cli_entry_point(self):
        self.assertFalse(hasattr(audit_forgejo, "main"))
        self.assertNotIn("argparse", vars(audit_forgejo))


if __name__ == "__main__":
    unittest.main()
