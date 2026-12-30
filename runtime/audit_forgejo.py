"""Trusted publisher adapter for the full outcome audit gate (library only)."""
from __future__ import annotations

import hashlib
import hmac
import http.client
import json
import re
from typing import NoReturn
import urllib.error
import urllib.parse
import urllib.request

__all__ = [
    "AuditPublishError", "MAX_EVIDENCE_BYTES", "STATUS_CONTEXT",
    "STATUS_DESCRIPTION", "api_root_url", "lookup_pull_request",
    "publish_full_audit_success", "validate_https_url",
    "validate_repository", "validate_token", "verify_open_main_pr",
]

STATUS_CONTEXT = "outcome-verification/full-audit"
STATUS_DESCRIPTION = "Validated full outcome audit evidence is available"
MAX_EVIDENCE_BYTES = 256 * 1024 * 1024
MAX_API_RESPONSE_BYTES = 2 * 1024 * 1024
API_TIMEOUT, EVIDENCE_TIMEOUT, MAX_EVIDENCE_REDIRECTS = 30, 120, 3
USER_AGENT = "galactic-chaos-audit-publisher/1"
_REPOSITORY = re.compile(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+")
_SHA = re.compile(r"(?:[0-9a-f]{40}|[0-9a-f]{64})")
_SHA256 = re.compile(r"[0-9a-fA-F]{64}")
_BAD_URL = re.compile(r"[\x00-\x20\x7f\\]")

class AuditPublishError(RuntimeError):
    """Fail-closed publisher error that never contains credentials."""

def _fail(message: str) -> NoReturn:
    raise AuditPublishError(message)

def _https_url(url, label, *, allow_query=True):
    if not isinstance(url, str) or not url or _BAD_URL.search(url):
        _fail(f"invalid {label}")
    parts = urllib.parse.urlsplit(url)
    if parts.scheme != "https" or not parts.hostname:
        _fail(f"{label} must be an HTTPS URL")
    if parts.username is not None or parts.password is not None or "@" in parts.netloc:
        _fail(f"{label} must not contain credentials")
    if parts.fragment or "#" in url:
        _fail(f"{label} must not contain a fragment")
    if not allow_query and ("?" in url or parts.query):
        _fail(f"{label} must not contain a query")
    try:
        parts.port
    except ValueError:
        _fail(f"invalid {label} port")
    return parts

class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        _fail("Forgejo API redirect is not allowed")

class _SameOriginRedirect(urllib.request.HTTPRedirectHandler):
    max_repeats = MAX_EVIDENCE_REDIRECTS

    def __init__(self, origin):
        self.origin = origin

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        try:
            target = urllib.parse.urljoin(req.full_url, newurl)
            parts = _https_url(target, "evidence redirect URL")
        except ValueError:
            _fail("invalid evidence redirect")
        if (parts.scheme, parts.hostname, parts.port or 443) != self.origin:
            _fail("cross-origin evidence redirect is not allowed")
        redirected = super().redirect_request(req, fp, code, msg, headers, target)
        if redirected is None:
            _fail("unsupported evidence redirect")
        for name in ("Authorization", "Cookie", "Proxy-Authorization"):
            redirected.remove_header(name)
        return redirected

def _read_bounded(response, limit, label):
    data = bytearray()
    while len(data) <= limit:
        chunk = response.read(min(65536, limit + 1 - len(data)))
        if not chunk:
            break
        data.extend(chunk)
    if len(data) > limit:
        _fail(f"{label} exceeds the allowed size")
    return bytes(data)

def _download_evidence(url, expected_sha256, max_bytes):
    parts = _https_url(url, "evidence URL")
    opener = urllib.request.build_opener(
        urllib.request.ProxyHandler({}),
        _SameOriginRedirect((parts.scheme, parts.hostname, parts.port or 443)))
    request = urllib.request.Request(
        url, headers={"User-Agent": USER_AGENT, "Accept": "*/*"}, method="GET")
    try:
        with opener.open(request, timeout=EVIDENCE_TIMEOUT) as response:
            if response.status != 200:
                _fail("evidence download was not a complete response")
            lengths = response.headers.get_all("Content-Length") or []
            declared = None
            if lengths:
                if len(lengths) != 1 or not lengths[0].strip().isdigit():
                    _fail("invalid evidence Content-Length")
                declared = int(lengths[0], 10)
                if declared > max_bytes:
                    _fail("evidence archive exceeds the allowed size")
            digest, total = hashlib.sha256(), 0
            while chunk := response.read(65536):
                total += len(chunk)
                if total > max_bytes:
                    _fail("evidence archive exceeds the allowed size")
                digest.update(chunk)
    except (urllib.error.URLError, OSError, ValueError, http.client.HTTPException):
        _fail("evidence download failed")
    if total == 0 or (declared is not None and total != declared):
        _fail("evidence download was empty or incomplete")
    if not hmac.compare_digest(digest.hexdigest(), expected_sha256):
        _fail("evidence archive digest does not match the validated archive")

def _api(opener, method, url, token, *, expected_status, payload=None):
    headers = {"Accept": "application/json", "User-Agent": USER_AGENT,
               "Authorization": f"token {token}"}
    data = None
    if payload is not None:
        data = json.dumps(payload, separators=(",", ":"), ensure_ascii=True).encode()
        headers["Content-Type"] = "application/json"
    request = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with opener.open(request, timeout=API_TIMEOUT) as response:
            if response.status != expected_status:
                _fail(f"Forgejo API returned HTTP {response.status}")
            raw = _read_bounded(response, MAX_API_RESPONSE_BYTES, "Forgejo API response")
    except urllib.error.HTTPError as error:
        code = error.code
        error.close()
        _fail(f"Forgejo API returned HTTP {code}")
    except (urllib.error.URLError, OSError, ValueError, http.client.HTTPException):
        _fail("Forgejo API request failed")
    try:
        return json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError):
        _fail("Forgejo API returned invalid JSON")

def validate_https_url(url, label, *, allow_query=True):
    return _https_url(url, label, allow_query=allow_query)

def api_root_url(api_root):
    parts = _https_url(api_root, "API root", allow_query=False)
    if any(part in (".", "..") for part in parts.path.split("/")):
        _fail("API root contains an invalid path")
    return api_root.rstrip("/")

def validate_repository(repository):
    if not isinstance(repository, str) or not _REPOSITORY.fullmatch(repository):
        _fail("invalid repository")
    owner, name = repository.split("/", 1)
    if owner in (".", "..") or name in (".", ".."):
        _fail("invalid repository")
    return owner, name

def validate_token(token, label="write credential"):
    if not isinstance(token, str) or not token or any(
            not 0x21 <= ord(char) <= 0x7E for char in token):
        _fail(f"invalid {label}")
    return token

def _opener():
    return urllib.request.build_opener(urllib.request.ProxyHandler({}), _NoRedirect())

def lookup_pull_request(api_root, repository, pr_number, token, *, opener=None):
    """Read one live pull request through the validated Forgejo API."""
    api_root = api_root_url(api_root)
    owner, name = validate_repository(repository)
    if isinstance(pr_number, bool) or not isinstance(pr_number, int) or pr_number <= 0:
        _fail("invalid pull request number")
    validate_token(token, "API credential")
    repo_path = (f"/repos/{urllib.parse.quote(owner, safe='')}"
                 f"/{urllib.parse.quote(name, safe='')}")
    return _api(opener or _opener(), "GET",
                f"{api_root}{repo_path}/pulls/{pr_number}", token, expected_status=200)

def verify_open_main_pr(pr, repository, pr_number, tested_sha):
    """Require an open PR targeting main at the exact full tested head."""
    validate_repository(repository)
    if not isinstance(tested_sha, str) or not _SHA.fullmatch(tested_sha):
        _fail("invalid full commit SHA")
    if (not isinstance(pr, dict) or pr.get("number", pr_number) != pr_number
            or pr.get("state") != "open"
            or not isinstance(pr.get("base"), dict) or pr["base"].get("ref") != "main"
            or not isinstance(pr.get("head"), dict)
            or pr["head"].get("sha") != tested_sha):
        _fail("pull request is not an open PR to main at the tested SHA")
    base_repo = pr["base"].get("repo")
    head_repo = pr["head"].get("repo")
    if ((isinstance(base_repo, dict) and base_repo.get("full_name") not in (None, repository))
            or (isinstance(head_repo, dict)
                and head_repo.get("full_name") not in (None, repository))):
        _fail("pull request repository does not match the enrolled repository")
    return pr

def publish_full_audit_success(api_root, repository, pr_number, tested_sha,
                               evidence_url, expected_sha256, write_token):
    """Verify validated evidence, publish the audit success, and read it back."""
    api_root = api_root_url(api_root)
    owner, name = validate_repository(repository)
    if isinstance(pr_number, bool) or not isinstance(pr_number, int) or pr_number <= 0:
        _fail("invalid pull request number")
    if not isinstance(tested_sha, str) or not _SHA.fullmatch(tested_sha):
        _fail("invalid full commit SHA")
    _https_url(evidence_url, "evidence URL")
    if not isinstance(expected_sha256, str) or not _SHA256.fullmatch(expected_sha256):
        _fail("invalid expected archive SHA-256")
    expected_sha256 = expected_sha256.lower()
    validate_token(write_token, "write credential")
    _download_evidence(evidence_url, expected_sha256, MAX_EVIDENCE_BYTES)

    opener = _opener()
    pr = lookup_pull_request(
        api_root, repository, pr_number, write_token, opener=opener)
    verify_open_main_pr(pr, repository, pr_number, tested_sha)
    repo_path = (f"/repos/{urllib.parse.quote(owner, safe='')}"
                 f"/{urllib.parse.quote(name, safe='')}")

    posted = _api(
        opener, "POST", f"{api_root}{repo_path}/statuses/{tested_sha}",
        write_token, expected_status=201,
        payload={"state": "success", "context": STATUS_CONTEXT,
                 "description": STATUS_DESCRIPTION, "target_url": evidence_url},
    )
    status_id = posted.get("id") if isinstance(posted, dict) else None
    if isinstance(status_id, bool) or not isinstance(status_id, int) or status_id <= 0:
        _fail("Forgejo did not return the posted audit status")

    statuses = _api(
        opener, "GET", f"{api_root}{repo_path}/commits/{tested_sha}/statuses",
        write_token, expected_status=200,
    )
    if not isinstance(statuses, list) or not any(
        isinstance(entry, dict) and entry.get("id") == status_id
        and entry.get("context") == STATUS_CONTEXT
        and entry.get("status") == "success"
        and entry.get("target_url") == evidence_url
        for entry in statuses
    ):
        _fail("posted audit status was not read back exactly")
    return {"id": status_id, "sha": tested_sha, "context": STATUS_CONTEXT,
            "status": "success", "target_url": evidence_url}
