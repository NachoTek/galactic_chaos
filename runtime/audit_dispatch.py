"""Trusted Forgejo PR admission, durable audit jobs and serial queue execution."""
from __future__ import annotations

from contextlib import contextmanager
from datetime import datetime, timezone
import fcntl, hashlib, hmac, json, os, re, secrets, stat, subprocess, sys, tempfile, time
from pathlib import Path

from audit_forgejo import (
    AuditPublishError, STATUS_CONTEXT, api_root_url, lookup_pull_request,
    validate_https_url, validate_repository, validate_token, verify_open_main_pr,
)

__all__ = [
    "AdmissionBlockedError", "ALLOWED_ACTIONS", "AuditDispatchError", "BASE_REF",
    "JobBusyError", "JobStore", "WebhookRequestError", "WebhookSignatureError",
    "admit_manual", "consume_jobs", "create_webhook_server", "inspect_job",
    "load_config", "load_publisher_config", "process_webhook", "publish_job",
    "recover_interrupted_jobs", "retry_job", "run_job", "verify_webhook_signature",
]

BASE_REF = "main"
ALLOWED_ACTIONS = frozenset({"opened", "synchronized", "synchronize", "reopened", "edited"})
ALLOWED_EVENT_TYPES = frozenset({"pull_request", "pull_request_sync"})
JOB_STATES = frozenset({"queued", "running", "worker_failed", "staging_failed", "policy_failed",
                        "interrupted", "stale", "invalid", "ready", "publish_failed", "published"})
RETRYABLE_STATES = frozenset({"worker_failed", "staging_failed", "policy_failed",
                              "interrupted", "invalid", "publish_failed"})
PUBLISHABLE_STATES = frozenset({"ready", "publish_failed"})
MAX_BODY_BYTES, MAX_SMALL_BYTES, MAX_FILE_BYTES = 1 << 20, 1 << 20, 256 << 20
MAX_SECRET_BYTES, MAX_ERROR_CHARS = 4096, 4000
GIT_TIMEOUT, WORKER_TIMEOUT, PUBLISH_TIMEOUT = 120, 7200, 600
_REPOSITORY = re.compile(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+")
_SHA, _SHA256 = re.compile(r"[0-9a-f]{40}"), re.compile(r"[0-9a-f]{64}")
_RUN_ID = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{0,127}")
_BAD, _DELIVERY = re.compile(r"[\x00-\x20\x7f\\]"), re.compile(r"[A-Za-z0-9_.:-]{1,200}")


class AuditDispatchError(RuntimeError):
    """Fail-closed dispatch error that never contains credentials."""


class JobBusyError(AuditDispatchError):
    """A live process still owns the job or queue lock."""


class WebhookSignatureError(AuditDispatchError):
    """The delivery did not carry a valid Forgejo HMAC signature."""


class WebhookRequestError(AuditDispatchError):
    """A signed delivery could not be parsed as a pull request webhook."""


class AdmissionBlockedError(AuditDispatchError):
    """A transient lookup, fetch or trusted-policy problem blocked admission."""


def _fail(message):
    raise AuditDispatchError(message)


def _now():
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def _json_bytes(value):
    return (json.dumps(value, indent=2, sort_keys=True) + "\n").encode()


def _read_regular(path: Path, label, limit):
    try:
        info = path.lstat()
        if stat.S_ISLNK(info.st_mode) or not stat.S_ISREG(info.st_mode):
            _fail(f"{label} must be a regular file")
        if info.st_size > limit:
            _fail(f"{label} exceeds the size limit")
        return path.read_bytes()
    except OSError as exc:
        raise AuditDispatchError(f"cannot read {label}: {exc}") from exc


def _read_secret(path: Path, label):
    try:
        text = _read_regular(path, label, MAX_SECRET_BYTES).decode().strip()
    except UnicodeDecodeError as exc:
        raise AuditDispatchError(f"{label} is not UTF-8 text") from exc
    if not text:
        _fail(f"{label} is empty")
    return text


def _parse_json(data, label):
    try:
        return json.loads(data.decode())
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise AuditDispatchError(f"{label} is not valid JSON: {exc}") from exc


def _path(value, base, label):
    if not isinstance(value, str) or not value or _BAD.search(value):
        _fail(f"invalid {label} path")
    path = Path(value)
    return path if path.is_absolute() else base / path


def _private_dir(path: Path, label):
    try:
        info = path.lstat()
    except FileNotFoundError:
        try:
            path.mkdir(mode=0o700)
            os.chmod(path, 0o700)
        except OSError as exc:
            raise AuditDispatchError(f"cannot create {label}: {exc}") from exc
        info = path.lstat()
    except OSError as exc:
        raise AuditDispatchError(f"cannot inspect {label}: {exc}") from exc
    if stat.S_ISLNK(info.st_mode) or not stat.S_ISDIR(info.st_mode):
        _fail(f"{label} must be a real directory")
    if info.st_mode & 0o077:
        _fail(f"{label} must not grant group or world access")
    return path


def _real_dir(path: Path, label):
    try:
        info = path.lstat()
    except OSError as exc:
        raise AuditDispatchError(f"cannot inspect {label}: {exc}") from exc
    if stat.S_ISLNK(info.st_mode) or not stat.S_ISDIR(info.st_mode):
        _fail(f"{label} must be a real directory")
    return path


class JobStore:
    """Private durable job store with per-job and serial-consumer flock locks."""

    def __init__(self, root: Path):
        self.root = _private_dir(Path(root).absolute(), "state directory")
        for name in ("jobs", "claims", "deliveries", "private", "archives", "receipts", "locks"):
            _private_dir(self.root / name, f"state {name} directory")

    @contextmanager
    def locked(self):
        fd = os.open(self.root / ".lock", os.O_RDWR | os.O_CREAT | os.O_NOFOLLOW, 0o600)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX)
            yield
        finally:
            fcntl.flock(fd, fcntl.LOCK_UN)
            os.close(fd)

    @contextmanager
    def _lock(self, name):
        fd = os.open(self.root / "locks" / name, os.O_RDWR | os.O_CREAT | os.O_NOFOLLOW, 0o600)
        try:
            try:
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError as exc:
                raise JobBusyError("job or queue lock is already held") from exc
            os.ftruncate(fd, 0)
            os.write(fd, f"{os.getpid()} {_now()}\n".encode())
            yield fd
        finally:
            try:
                fcntl.flock(fd, fcntl.LOCK_UN)
            finally:
                os.close(fd)

    def job_lock(self, run_id):
        if not isinstance(run_id, str) or not _RUN_ID.fullmatch(run_id):
            _fail("invalid run ID")
        return self._lock(f"{run_id}.run.lock")

    def consumer_lock(self):
        return self._lock("consumer.lock")

    def write_json(self, path: Path, value, *, exclusive=False):
        data = _json_bytes(value)
        if exclusive:
            fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600)
            with os.fdopen(fd, "wb") as handle:
                handle.write(data)
                handle.flush()
                os.fsync(handle.fileno())
            return
        fd, temporary = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=path.parent)
        temporary_path = Path(temporary)
        try:
            os.fchmod(fd, 0o600)
            with os.fdopen(fd, "wb") as handle:
                handle.write(data)
                handle.flush()
                os.fsync(handle.fileno())
            os.replace(temporary_path, path)
        except OSError:
            try:
                temporary_path.unlink()
            except OSError:
                pass
            raise

    def read_json(self, path, label, limit=MAX_SMALL_BYTES):
        return _parse_json(_read_regular(path, label, limit), label)

    def read_optional(self, path, label):
        return self.read_json(path, label) if path.exists() else None

    def job_path(self, run_id):
        if not isinstance(run_id, str) or not _RUN_ID.fullmatch(run_id):
            _fail("invalid run ID")
        return self.root / "jobs" / f"{run_id}.json"

    def load_job(self, run_id):
        job = self.read_json(self.job_path(run_id), f"job {run_id}")
        if (not isinstance(job, dict) or job.get("schema_version") != 1
                or job.get("run_id") != run_id or job.get("state") not in JOB_STATES
                or not isinstance(job.get("attempts"), list)
                or not isinstance(job.get("inspections"), list)):
            _fail(f"job {run_id} has an invalid record")
        return job

    def save_job(self, job):
        self.write_json(self.job_path(job["run_id"]), job)

    def claim_path(self, repository, pr, head):
        digest = hashlib.sha256(f"{repository}\0{pr}\0{head}".encode()).hexdigest()
        return self.root / "claims" / f"{digest}.json"

    def delivery_path(self, delivery_id):
        return self.root / "deliveries" / (hashlib.sha256(delivery_id.encode()).hexdigest() + ".json")

    def record_event(self, event):
        fd = os.open(self.root / "events.jsonl",
                     os.O_WRONLY | os.O_CREAT | os.O_APPEND | os.O_NOFOLLOW, 0o600)
        try:
            os.write(fd, (json.dumps(event, sort_keys=True, separators=(",", ":")) + "\n").encode())
            os.fsync(fd)
        finally:
            os.close(fd)


def _load_config(path, label):
    path = Path(path).absolute()
    raw = _parse_json(_read_regular(path, label, MAX_SMALL_BYTES), label)
    if not isinstance(raw, dict) or raw.get("schema_version") != 1:
        _fail(f"{label} must have schema_version 1")
    return raw, path.parent


def _api_root(value):
    try:
        return api_root_url(value)
    except AuditPublishError as exc:
        raise AuditDispatchError(str(exc)) from exc


def _commit_sha(value, label="policy_revision"):
    if not isinstance(value, str) or not _SHA.fullmatch(value):
        _fail(f"{label} must be a full lowercase commit SHA")
    return value


def _listen(value):
    if not isinstance(value, str) or value.count(":") != 1:
        _fail("listen address must be host:port")
    host, port = value.rsplit(":", 1)
    if host == "localhost":
        host = "127.0.0.1"
    if host not in ("127.0.0.1", "::1") or not port.isdigit() or not 0 < int(port) < 65536:
        _fail("listen address must be loopback host:port")
    return host, int(port)


def load_config(path):
    raw, base = _load_config(path, "dispatch config")
    if "status_token_file" in raw:
        _fail("publisher credentials must use a separate publisher config")
    repos_raw = raw.get("repositories")
    if not isinstance(repos_raw, dict) or not repos_raw:
        _fail("repositories must map enrolled owner/name values to a remote")
    repositories = {}
    for name, entry in repos_raw.items():
        try:
            validate_repository(name)
        except AuditPublishError as exc:
            raise AuditDispatchError(str(exc)) from exc
        remote = entry.get("remote") if isinstance(entry, dict) else None
        if not isinstance(remote, str) or not remote or _BAD.search(remote) or remote.startswith("-"):
            _fail(f"repository {name} must configure a trusted remote")
        repositories[name] = {"remote": remote}
    checkout = _real_dir(_path(raw.get("trusted_checkout"), base, "trusted_checkout"), "trusted_checkout")
    repo_path = _real_dir(_path(raw.get("repository_path", raw.get("trusted_checkout")),
                                base, "repository_path"), "repository_path")
    worker = raw.get("worker", {})
    if not isinstance(worker, dict) or set(worker) - {"render_node", "render_support_devices"}:
        _fail("worker configuration is invalid")
    node, devices = worker.get("render_node"), worker.get("render_support_devices", [])
    if ((node is not None and not isinstance(node, str)) or not isinstance(devices, list)
            or any(not isinstance(item, str) for item in devices)):
        _fail("worker paths must be strings")
    listen, webhook_path = raw.get("listen", "127.0.0.1:18776"), raw.get("webhook_path", "/")
    _listen(listen)
    if not isinstance(webhook_path, str) or not webhook_path.startswith("/") or any(
            c.isspace() or ord(c) < 0x20 for c in webhook_path):
        _fail("webhook_path must be an absolute path without whitespace")
    return {
        "schema_version": 1, "api_root": _api_root(raw.get("api_root")),
        "repositories": repositories, "state_dir": _path(raw.get("state_dir"), base, "state_dir"),
        "api_token_file": _path(raw.get("api_token_file"), base, "api_token_file"),
        "webhook_secret_file": _path(raw.get("webhook_secret_file"), base, "webhook_secret_file"),
        "trusted_checkout": checkout, "repository_path": repo_path,
        "policy_revision": _commit_sha(raw.get("policy_revision")),
        "worker": {"render_node": node, "render_support_devices": list(devices)},
        "listen": listen, "webhook_path": webhook_path,
    }


def load_publisher_config(path):
    raw, base = _load_config(path, "publisher config")
    trusted = _real_dir(_path(raw.get("trusted_checkout"), base, "trusted_checkout"),
                        "publisher trusted_checkout")
    return {
        "schema_version": 1, "api_root": _api_root(raw.get("api_root")),
        "status_token_file": _path(raw.get("status_token_file"), base, "status_token_file"),
        "policy_revision": _commit_sha(raw.get("policy_revision")), "trusted_checkout": trusted,
    }


def _git(repository, *args, timeout=GIT_TIMEOUT, error="trusted Git command failed"):
    try:
        result = subprocess.run(["git", "--no-replace-objects", "-C", str(repository), *args],
                                stdin=subprocess.DEVNULL, capture_output=True, text=True,
                                timeout=timeout, check=False)
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise AdmissionBlockedError(error) from exc
    if result.returncode != 0:
        raise AdmissionBlockedError(error)
    return result.stdout.strip()


def _policy_revision(config, expected=None):
    required = _commit_sha(config.get("policy_revision"))
    revision = _git(config["trusted_checkout"], "rev-parse", "--verify", "--quiet",
                    "HEAD^{commit}", error="trusted checkout revision could not be resolved")
    if revision != required or (expected is not None and revision != expected):
        raise AuditDispatchError("trusted checkout revision does not match policy_revision")
    return revision


def _lookup_pr(config, repository, pr):
    try:
        token = validate_token(_read_secret(config["api_token_file"], "Forgejo read token"),
                               "read credential")
        return lookup_pull_request(config["api_root"], repository, pr, token)
    except AuditPublishError as exc:
        raise AdmissionBlockedError(str(exc)) from exc


def _fetch_pull_head(config, repository, pr, run_id):
    remote = config["repositories"][repository]["remote"]
    dest = f"refs/galactic-chaos-audit/fetch/{run_id}"
    try:
        _git(config["repository_path"], "fetch", "--no-tags", "--no-recurse-submodules",
             "--force", remote, f"+refs/pull/{pr}/head:{dest}",
             error="trusted canonical PR head fetch failed")
        return _git(config["repository_path"], "rev-parse", "--verify", "--quiet",
                    f"{dest}^{{commit}}", error="fetched canonical PR head is not a commit")
    finally:
        try:
            _git(config["repository_path"], "update-ref", "-d", dest, timeout=20)
        except AdmissionBlockedError:
            pass


def _event_is_pull_request(headers):
    event, event_type = headers.get("x-forgejo-event"), headers.get("x-forgejo-event-type")
    if event is None and event_type is None:
        return False, "Expected a Forgejo pull_request event."
    if any(v is not None and v not in ALLOWED_EVENT_TYPES for v in (event, event_type)):
        return False, "Expected a Forgejo pull_request event."
    return True, ""


def _extract_pull_event(payload):
    if not isinstance(payload, dict):
        raise WebhookRequestError("Pull request payload must be an object.")
    action, changes = payload.get("action"), payload.get("changes")
    if not isinstance(action, str) or action not in ALLOWED_ACTIONS:
        return None, "Pull request action is not eligible."
    ref_present = isinstance(changes, dict) and "ref" in changes
    if action == "edited" and not ref_present:
        return None, "Pull request edit did not retarget the base ref."
    repo_obj, pull = payload.get("repository"), payload.get("pull_request")
    repository = repo_obj.get("full_name") if isinstance(repo_obj, dict) else None
    if not isinstance(repository, str) or not _REPOSITORY.fullmatch(repository):
        raise WebhookRequestError("Payload repository is invalid.")
    if not isinstance(pull, dict) or not isinstance(pull.get("head"), dict):
        raise WebhookRequestError("Payload has no pull_request head.")
    pr, sha = payload.get("number", pull.get("number")), pull["head"].get("sha")
    if isinstance(pr, bool) or not isinstance(pr, int) or pr <= 0:
        raise WebhookRequestError("Payload pull request number is invalid.")
    if not isinstance(sha, str) or not _SHA.fullmatch(sha):
        raise WebhookRequestError("Payload pull request head SHA is invalid.")
    ref_from = changes["ref"].get("from") if ref_present and isinstance(changes["ref"], dict) else None
    if not isinstance(ref_from, str) or len(ref_from) > 128 or not ref_from.isprintable():
        ref_from = None
    base = pull.get("base")
    return {"action": action, "repository": repository, "pr": pr, "head": sha,
            "payload_base": base.get("ref") if isinstance(base, dict) else None,
            "changes_ref_present": ref_present, "changes_ref_from": ref_from}, ""


def _record(store, decision, delivery_id=None):
    with store.locked():
        store.record_event({"timestamp": _now(), **decision})
        if delivery_id is not None and not store.delivery_path(delivery_id).exists():
            store.write_json(store.delivery_path(delivery_id), {
                "timestamp": _now(), "decision": decision["decision"],
                "run_id": decision.get("run_id"), "repository": decision.get("repository"),
                "pr": decision.get("pr"), "head": decision.get("head")}, exclusive=True)
    return decision


def _admit(config, store, repository, pr, head, source, request, delivery_id=None):
    _policy_revision(config)
    try:
        pr_data = _lookup_pr(config, repository, pr)
    except AdmissionBlockedError:
        raise
    try:
        verify_open_main_pr(pr_data, repository, pr, head)
    except AuditPublishError as exc:
        return _record(store, {"decision": "ineligible", "reason": str(exc),
                               "repository": repository, "pr": pr, "head": head,
                               "source": source}, delivery_id)
    now = _now()
    with store.locked():
        if delivery_id is not None:
            existing = store.read_optional(store.delivery_path(delivery_id), "delivery record")
            if existing is not None:
                return ({"decision": "duplicate", "reason": "Delivery was already processed.",
                         "repository": repository, "pr": pr, "head": head,
                         "source": source, "run_id": existing.get("run_id")}
                        if existing.get("decision") == "admitted" else existing)
        claim_path = store.claim_path(repository, pr, head)
        claim = store.read_optional(claim_path, "claim record")
        if claim is not None:
            run_id = claim["run_id"]
            store.load_job(run_id)
            decision = {"decision": "duplicate", "repository": repository, "pr": pr,
                        "head": head, "source": source, "run_id": run_id,
                        "reason": "This exact PR head is already admitted."}
            store.record_event({"timestamp": now, **decision, "delivery_id": delivery_id})
            if delivery_id is not None:
                store.write_json(store.delivery_path(delivery_id), {
                    "timestamp": now, "decision": "duplicate", "run_id": run_id,
                    "repository": repository, "pr": pr, "head": head}, exclusive=True)
            return decision
        run_id = _new_run_id()
        while store.job_path(run_id).exists():
            run_id = _new_run_id()
        job = {
            "schema_version": 1, "run_id": run_id, "state": "queued",
            "repository": repository, "pr": pr, "base_ref": BASE_REF, "head": head,
            "resolved_head": None, "policy_revision": config["policy_revision"],
            "created_at": now, "updated_at": now,
            "request": {"source": source, "event": "pull_request", "action": request.get("action"),
                        "delivery_id": delivery_id, "event_head": head,
                        "payload_base": request.get("payload_base"),
                        "changes_ref_present": request.get("changes_ref_present"),
                        "changes_ref_from": request.get("changes_ref_from"),
                        "reason": request.get("reason")},
            "admission": {"state": "open", "base_ref": BASE_REF, "head_sha": head},
            "attempts": [], "inspections": [],
        }
        store.save_job(job)
        store.write_json(claim_path, {"run_id": run_id, "repository": repository, "pr": pr,
                                      "head": head, "created_at": now}, exclusive=True)
        decision = {"decision": "admitted", "repository": repository, "pr": pr, "head": head,
                    "source": source, "run_id": run_id,
                    "reason": "Current head of an open PR to main."}
        store.record_event({"timestamp": now, **decision, "delivery_id": delivery_id})
        if delivery_id is not None:
            store.write_json(store.delivery_path(delivery_id), {
                "timestamp": now, "decision": "admitted", "run_id": run_id,
                "repository": repository, "pr": pr, "head": head}, exclusive=True)
        return decision


def _new_run_id():
    return f"{datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ')}-{secrets.token_hex(4)}"


def _headers(headers):
    if not isinstance(headers, dict):
        _fail("webhook headers must be a mapping")
    return {str(k).lower(): v if isinstance(v, str) else str(v) for k, v in headers.items()}


def verify_webhook_signature(config, headers, body):
    headers = _headers(headers)
    signature = headers.get("x-forgejo-signature", "")
    if not isinstance(body, (bytes, bytearray)) or not body:
        raise WebhookRequestError("Webhook body is empty.")
    if not re.fullmatch(r"[0-9a-fA-F]{64}", signature):
        raise WebhookSignatureError("Expected a signed Forgejo POST.")
    expected = hmac.new(_read_secret(config["webhook_secret_file"], "webhook signing secret").encode(),
                        bytes(body), hashlib.sha256).digest()
    if not hmac.compare_digest(expected, bytes.fromhex(signature)):
        raise WebhookSignatureError("Forgejo signature verification failed.")


def process_webhook(config, headers, body, store=None):
    headers = _headers(headers)
    verify_webhook_signature(config, headers, body)
    if not isinstance(body, (bytes, bytearray)):
        raise WebhookRequestError("Webhook body must be bytes.")
    if len(body) > MAX_BODY_BYTES:
        raise WebhookRequestError("Webhook body exceeds the allowed size.")
    store, delivery_id = store or JobStore(config["state_dir"]), headers.get("x-forgejo-delivery")
    if delivery_id is not None and not _DELIVERY.fullmatch(delivery_id):
        raise WebhookRequestError("Forgejo delivery header is invalid.")
    if delivery_id is not None:
        with store.locked():
            existing = store.read_optional(store.delivery_path(delivery_id), "delivery record")
        if existing is not None:
            return ({"decision": "duplicate", "reason": "Delivery was already processed.",
                     "repository": existing.get("repository"), "pr": existing.get("pr"),
                     "head": existing.get("head"), "source": "webhook",
                     "run_id": existing.get("run_id")}
                    if existing.get("decision") == "admitted" else existing)
    eligible, reason = _event_is_pull_request(headers)
    if not eligible:
        return _record(store, {"decision": "ineligible", "reason": reason,
                               "source": "webhook", "delivery_id": delivery_id}, delivery_id)
    try:
        payload = _parse_json(bytes(body), "webhook payload")
    except AuditDispatchError as exc:
        raise WebhookRequestError("Webhook payload is not valid JSON.") from exc
    try:
        event, reason = _extract_pull_event(payload)
    except WebhookRequestError as exc:
        return _record(store, {"decision": "rejected", "reason": str(exc),
                               "source": "webhook", "delivery_id": delivery_id}, delivery_id)
    if event is None:
        return _record(store, {"decision": "ineligible", "reason": reason,
                               "source": "webhook", "delivery_id": delivery_id}, delivery_id)
    if event["repository"] not in config["repositories"]:
        event.update({"decision": "ineligible", "reason": "Repository is not enrolled.",
                      "source": "webhook", "delivery_id": delivery_id})
        return _record(store, event, delivery_id)
    return _admit(config, store, event["repository"], event["pr"], event["head"],
                  "webhook", event, delivery_id)


def admit_manual(config, repository, pr, head, reason=None, store=None):
    if not isinstance(repository, str) or not _REPOSITORY.fullmatch(repository):
        _fail("invalid repository")
    if isinstance(pr, bool) or not isinstance(pr, int) or pr <= 0:
        _fail("invalid pull request number")
    if not isinstance(head, str) or not _SHA.fullmatch(head):
        _fail("head must be a full lowercase 40-character SHA")
    if repository not in config["repositories"]:
        _fail("repository is not enrolled")
    if reason is not None:
        if (not isinstance(reason, str) or not reason.strip() or len(reason) > 512
                or not reason.strip().isprintable()):
            _fail("manual reason must be short printable text")
        reason = reason.strip()
    return _admit(config, store or JobStore(config["state_dir"]), repository, pr, head,
                  "manual", {"action": "manual", "reason": reason})


def _attempt_paths(store, run_id, number):
    private = store.root / "private" / run_id / f"attempt-{number}"
    archive = store.root / "archives" / run_id / f"attempt-{number}.zip"
    receipt = store.root / "receipts" / run_id / f"attempt-{number}.json"
    for parent in (private.parent, archive.parent, receipt.parent):
        _private_dir(parent, "attempt directory")
    return private, archive, receipt


def _clean_env(base=None):
    source = os.environ if base is None else base
    return {key: value for key, value in source.items() if key != "GALACTIC_CHAOS_STATUS_TOKEN"}


def _run_tool(command, *, env, cwd, timeout, pass_fds=()):
    try:
        result = subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                                env=env, cwd=str(cwd), timeout=timeout, check=False, pass_fds=pass_fds)
        return result.returncode, result.stdout, result.stderr
    except subprocess.TimeoutExpired:
        return None, "", "tool timed out"
    except OSError as exc:
        return None, "", f"tool could not start: {exc}"


def _error(text):
    return (text or "").strip()[-MAX_ERROR_CHARS:]


def run_job(config, run_id, store=None, *, env=None):
    store = store or JobStore(config["state_dir"])
    with store.job_lock(run_id) as lock_fd:
        with store.locked():
            job = store.load_job(run_id)
            if job["state"] != "queued":
                _fail(f"job {run_id} is not queued")
            number = len(job["attempts"]) + 1
            private, archive, receipt = _attempt_paths(store, run_id, number)
            if private.exists() or archive.exists() or receipt.exists():
                _fail("attempt output paths already exist")
            attempt = {
                "attempt": number, "run_id": run_id, "started_at": _now(), "finished_at": None,
                "status": "running", "private_output": str(private), "checked_out_head": None,
                "worker": None, "archive": None, "archive_sha256": None, "receipt": None,
                "validation": None, "publish_attempts": [],
            }
            job["attempts"].append(attempt)
            job["state"], job["updated_at"] = "running", attempt["started_at"]
            store.save_job(job)

        def finish(state, status, error=None):
            if error:
                attempt["error"] = error
            attempt["status"], attempt["finished_at"] = status, _now()
            job["state"], job["updated_at"] = state, attempt["finished_at"]
            with store.locked():
                store.save_job(job)
            return job

        def failed_worker(message):
            attempt["worker"] = {"exit_code": None, "status": "failed",
                                 "checked_out_head": attempt["checked_out_head"], "error": message}
            return finish("worker_failed", "worker_failed")

        try:
            fetched = _fetch_pull_head(config, job["repository"], job["pr"], run_id)
        except AuditDispatchError as exc:
            return failed_worker(str(exc))
        if fetched != job["head"]:
            return finish("stale", "stale", "fetched canonical PR head does not match admitted head")
        attempt["checked_out_head"] = job["resolved_head"] = fetched
        try:
            verify_open_main_pr(_lookup_pr(config, job["repository"], job["pr"]),
                                job["repository"], job["pr"], job["head"])
        except AdmissionBlockedError as exc:
            return failed_worker(str(exc))
        except AuditPublishError as exc:
            return finish("stale", "stale", str(exc))
        try:
            _policy_revision(config, job["policy_revision"])
        except AuditDispatchError as exc:
            return finish("policy_failed", "policy_failed", str(exc))
        with store.locked():
            store.save_job(job)

        trusted = config["trusted_checkout"]
        command = [sys.executable, str(trusted / "runtime" / "run-pinned-audit.py"),
                   "--repository", str(config["repository_path"]), "--head", job["head"],
                   "--run-id", run_id, "--private-output", str(private)]
        if config["worker"].get("render_node"):
            command += ["--render-node", config["worker"]["render_node"]]
        for device in config["worker"].get("render_support_devices", []):
            command += ["--render-support-device", device]
        worker_env = _clean_env(env)
        code, _, stderr = _run_tool(command, env=worker_env, cwd=trusted,
                                   timeout=WORKER_TIMEOUT, pass_fds=(lock_fd,))
        worker_error, worker_status = None, "failed"
        if code == 0:
            try:
                worker_receipt = store.read_json(private / "worker.json", "worker receipt")
            except AuditDispatchError as exc:
                worker_error = str(exc)
            else:
                checks = worker_receipt.get("checks") if isinstance(worker_receipt, dict) else None
                if (not isinstance(worker_receipt, dict) or worker_receipt.get("head") != job["head"]
                        or worker_receipt.get("run_id") != run_id or not isinstance(checks, list)
                        or not checks or any(not isinstance(c, dict) or c.get("status") != "passed"
                                             or c.get("exit_code") != 0 for c in checks)):
                    worker_error = "worker receipt does not match the admitted run"
                else:
                    worker_status = "passed"
        else:
            worker_error = _error(stderr or "worker failed to start") if code is None \
                else f"worker exited with status {code}"
        attempt["worker"] = {"exit_code": code, "status": worker_status,
                             "checked_out_head": fetched,
                             "worker_json": str(private / "worker.json"), "error": worker_error}
        if worker_status != "passed":
            return finish("worker_failed", "worker_failed")

        code, stdout, stderr = _run_tool(
            [sys.executable, str(trusted / "runtime" / "stage-outcome-evidence.py"),
             "--private-output", str(private), "--archive", str(archive)],
            env=worker_env, cwd=trusted, timeout=WORKER_TIMEOUT)
        if code != 0:
            return finish("staging_failed", "staging_failed",
                          _error(stderr or f"staging exited with status {code}"))
        lines = stdout.strip().splitlines()
        if not lines or not _SHA256.fullmatch(lines[-1].strip()):
            return finish("staging_failed", "staging_failed",
                          "staging did not print an archive SHA-256")
        try:
            actual = hashlib.sha256(
                _read_regular(archive, "evidence archive", MAX_FILE_BYTES)).hexdigest()
        except AuditDispatchError as exc:
            return finish("staging_failed", "staging_failed", str(exc))
        if actual != lines[-1].strip():
            return finish("staging_failed", "staging_failed",
                          "staged archive digest does not match staging output")
        store.write_json(receipt, {"schema_version": 1, "head": job["head"], "run_id": run_id,
                                   "repository": job["repository"], "pr": job["pr"],
                                   "archive_sha256": actual})
        attempt.update({"archive": str(archive), "archive_sha256": actual, "receipt": str(receipt)})
        code, stdout, stderr = _run_tool(
            [sys.executable, str(trusted / "runtime" / "publish-outcome-audit.py"),
             "--archive", str(archive), "--metadata", str(receipt)],
            env=worker_env, cwd=trusted, timeout=WORKER_TIMEOUT)
        attempt["validation"] = {"ok": code == 0, "exit_code": code,
                                 "error": None if code == 0 else _error(stderr or stdout)}
        state = "ready" if code == 0 else "invalid"
        return finish(state, state)


def _queued_ids(store):
    rows = []
    for path in sorted((store.root / "jobs").glob("*.json")):
        try:
            job = store.load_job(path.stem)
        except AuditDispatchError:
            continue
        if job["state"] == "queued":
            rows.append((job.get("created_at", ""), job["run_id"]))
    return [run_id for _, run_id in sorted(rows)]


def recover_interrupted_jobs(store):
    recovered = []
    for path in sorted((store.root / "jobs").glob("*.json")):
        run_id = path.stem
        if not _RUN_ID.fullmatch(run_id):
            continue
        try:
            with store.job_lock(run_id), store.locked():
                job = store.load_job(run_id)
                if job["state"] != "running":
                    continue
                changed = False
                for attempt in job["attempts"]:
                    if attempt.get("status") == "running":
                        attempt["status"], attempt["finished_at"] = "interrupted", _now()
                        attempt["error"] = "attempt interrupted before completion"
                        changed = True
                if changed:
                    job["state"], job["updated_at"] = "interrupted", _now()
                    store.save_job(job)
                    recovered.append(run_id)
        except JobBusyError:
            continue
    return recovered


def consume_jobs(config, *, once=False, poll_seconds=2.0, stop_event=None, store=None, env=None):
    """Run queued jobs serially, independently of webhook delivery."""
    store = store or JobStore(config["state_dir"])
    with store.consumer_lock():
        recovered = recover_interrupted_jobs(store)
        while not (stop_event is not None and stop_event.is_set()):
            ids = _queued_ids(store)
            if ids and once:
                for run_id in ids:
                    try:
                        run_job(config, run_id, store, env=env)
                    except JobBusyError:
                        continue
                break
            ran = False
            for run_id in ids:
                try:
                    run_job(config, run_id, store, env=env)
                    ran = True
                    break
                except JobBusyError:
                    continue
            if ran:
                continue
            if once and not ids:
                break
            if stop_event is not None:
                if stop_event.wait(poll_seconds):
                    break
            else:
                time.sleep(poll_seconds)
    return recovered


def retry_job(config, run_id, store=None):
    store = store or JobStore(config["state_dir"])
    with store.job_lock(run_id), store.locked():
        job = store.load_job(run_id)
        if job["state"] == "running":
            for attempt in job["attempts"]:
                if attempt.get("status") == "running":
                    attempt["status"], attempt["finished_at"] = "interrupted", _now()
                    attempt["error"] = "attempt interrupted before retry"
        elif job["state"] not in RETRYABLE_STATES:
            _fail(f"job {run_id} state {job['state']} cannot be retried")
        job["state"], job["updated_at"] = "queued", _now()
        store.save_job(job)
        return job


def inspect_job(config, run_id, archive_sha256, reviewer, note, store=None):
    if not isinstance(archive_sha256, str) or not re.fullmatch(r"[0-9a-fA-F]{64}", archive_sha256):
        _fail("archive SHA-256 must be 64 hex characters")
    archive_sha256 = archive_sha256.lower()
    if (not isinstance(reviewer, str) or not reviewer.strip() or len(reviewer) > 200
            or not reviewer.strip().isprintable()):
        _fail("reviewer must be short printable text")
    if not isinstance(note, str) or not note.strip() or len(note) > 2000 \
            or not note.strip().isprintable():
        _fail("inspection note must be short printable text")
    store = store or JobStore(config["state_dir"])
    with store.locked():
        job = store.load_job(run_id)
        if job["state"] != "ready" or not job["attempts"]:
            _fail("only a ready validated job can be inspected")
        attempt = job["attempts"][-1]
        if (attempt.get("status") != "ready" or attempt.get("archive_sha256") != archive_sha256
                or not isinstance(attempt.get("validation"), dict)
                or attempt["validation"].get("ok") is not True
                or not attempt.get("archive") or not attempt.get("receipt")):
            _fail("archive is not the validated archive for this job")
        receipt = store.read_json(Path(attempt["receipt"]), "run receipt")
        data = _read_regular(Path(attempt["archive"]), "evidence archive", MAX_FILE_BYTES)
        if (hashlib.sha256(data).hexdigest() != archive_sha256
                or receipt.get("archive_sha256") != archive_sha256
                or receipt.get("head") != job["head"] or receipt.get("run_id") != run_id
                or receipt.get("repository") != job["repository"] or receipt.get("pr") != job["pr"]):
            _fail("archive or receipt does not match the validated job")
        inspection = {"archive_sha256": archive_sha256, "reviewer": reviewer.strip(),
                      "note": note.strip(), "inspected_at": _now(), "attempt": attempt["attempt"]}
        job["inspections"].append(inspection)
        job["updated_at"] = inspection["inspected_at"]
        store.save_job(job)
        return job


def publish_job(config, publisher_config, run_id, evidence_url, store=None, *, env=None):
    try:
        validate_https_url(evidence_url, "evidence URL")
    except AuditPublishError as exc:
        raise AuditDispatchError(str(exc)) from exc
    if (publisher_config.get("api_root") != config.get("api_root")
            or publisher_config.get("policy_revision") != config.get("policy_revision")):
        raise AuditDispatchError("publisher config does not match the trusted dispatcher config")
    try:
        token = validate_token(_read_secret(publisher_config["status_token_file"], "status token"),
                               "write credential")
    except AuditPublishError as exc:
        raise AuditDispatchError(str(exc)) from exc
    store = store or JobStore(config["state_dir"])
    with store.job_lock(run_id), store.locked():
        job = store.load_job(run_id)
        if job["state"] not in PUBLISHABLE_STATES or not job["attempts"]:
            _fail("only an inspected ready job can publish")
        attempt = job["attempts"][-1]
        if (attempt.get("status") not in ("ready", "publish_failed")
                or not isinstance(attempt.get("validation"), dict)
                or attempt["validation"].get("ok") is not True
                or not attempt.get("archive") or not attempt.get("receipt")):
            _fail("job has no validated evidence archive")
        archive_sha = attempt.get("archive_sha256")
        if not isinstance(archive_sha, str) or not _SHA256.fullmatch(archive_sha):
            _fail("job has no validated archive digest")
        if not any(isinstance(item, dict) and item.get("archive_sha256") == archive_sha
                   and item.get("attempt") == attempt["attempt"] for item in job["inspections"]):
            _fail("reviewed evidence inspection is required before status publication")
        _policy_revision(config, job["policy_revision"])
        _policy_revision(publisher_config, job["policy_revision"])
        archive_path, receipt_path = Path(attempt["archive"]), Path(attempt["receipt"])
        if hashlib.sha256(_read_regular(archive_path, "evidence archive",
                                        MAX_FILE_BYTES)).hexdigest() != archive_sha:
            _fail("evidence archive changed after inspection")
        repo, pr, head = job["repository"], job["pr"], job["head"]
    publish_env = _clean_env(env)
    publish_env["GALACTIC_CHAOS_STATUS_TOKEN"] = token
    started = _now()
    code, stdout, stderr = _run_tool(
        [sys.executable, str(publisher_config["trusted_checkout"]
                            / "runtime" / "publish-outcome-audit.py"),
         "--archive", str(archive_path), "--metadata", str(receipt_path),
         "--api-root", publisher_config["api_root"], "--repository", repo,
         "--pr", str(pr), "--evidence-url", evidence_url],
        env=publish_env, cwd=publisher_config["trusted_checkout"], timeout=PUBLISH_TIMEOUT)
    record = {"started_at": started, "finished_at": _now(), "evidence_url": evidence_url,
              "exit_code": code, "archive_sha256": archive_sha, "result": None, "error": None}
    result = None
    if code != 0:
        record["error"] = _error(stderr or stdout or "publisher failed")
    else:
        try:
            parsed = json.loads(stdout.strip())
        except json.JSONDecodeError:
            parsed = None
        if (not isinstance(parsed, dict) or isinstance(parsed.get("id"), bool)
                or not isinstance(parsed.get("id"), int) or parsed["id"] <= 0
                or parsed.get("sha") != head or parsed.get("context") != STATUS_CONTEXT
                or parsed.get("status") != "success" or parsed.get("target_url") != evidence_url):
            record["error"] = "publisher did not return the exact status readback"
        else:
            result = record["result"] = parsed
    if token in (record.get("error") or ""):
        record["error"] = "publisher failed"
    with store.locked():
        job = store.load_job(run_id)
        attempt = job["attempts"][-1]
        attempt.setdefault("publish_attempts", []).append(record)
        if result is not None:
            attempt["status"], job["state"], job["published"] = "published", "published", result
        else:
            attempt["status"], job["state"] = "publish_failed", "publish_failed"
        job["updated_at"] = record["finished_at"]
        store.save_job(job)
    return job


def create_webhook_server(config, listen=None, store=None):
    host, port = _listen(listen or config["listen"])
    store = store or JobStore(config["state_dir"])
    path = config["webhook_path"]
    from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def _send(self, status, payload):
            body = _json_bytes(payload)
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path == "/health":
                self.send_response(204)
                self.send_header("Content-Length", "0")
                self.end_headers()
            else:
                self._send(404, {"decision": "rejected", "reason": "Not found."})

        def do_POST(self):
            if self.path != path:
                self._send(404, {"decision": "rejected", "reason": "Not found."})
                return
            content = (self.headers.get("Content-Type", "") or "").split(";", 1)[0].strip().lower()
            length = self.headers.get("Content-Length")
            if content != "application/json":
                self._send(400, {"decision": "rejected", "reason": "Expected application/json."})
                return
            if length is None or not length.isdigit() or not 0 < int(length) <= MAX_BODY_BYTES:
                self._send(400, {"decision": "rejected", "reason": "Invalid request size."})
                return
            headers = {key.lower(): value for key, value in self.headers.items()}
            try:
                decision = process_webhook(config, headers, self.rfile.read(int(length)), store=store)
            except WebhookSignatureError as exc:
                self._send(401, {"decision": "rejected", "reason": str(exc)})
            except WebhookRequestError as exc:
                self._send(400, {"decision": "rejected", "reason": str(exc)})
            except AdmissionBlockedError as exc:
                self._send(503, {"decision": "blocked", "reason": str(exc)})
            except AuditDispatchError as exc:
                self._send(500, {"decision": "blocked", "reason": str(exc)})
            except Exception:
                self._send(500, {"decision": "blocked", "reason": "Internal dispatch error."})
            else:
                status = {"admitted": 202, "duplicate": 200, "ineligible": 200,
                          "rejected": 400, "blocked": 503}.get(decision.get("decision"), 500)
                self._send(status, decision)

        def log_message(self, *args):
            pass

    server = ThreadingHTTPServer((host, port), Handler)
    server.daemon_threads = server.allow_reuse_address = True
    return server
