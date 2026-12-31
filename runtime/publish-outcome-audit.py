#!/usr/bin/env python3
"""Validate a sanitized archive and optionally publish its Forgejo status."""

import argparse
import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import stat
import subprocess
import sys
import tempfile
from zipfile import BadZipFile, ZipFile

from audit_forgejo import AuditPublishError, MAX_EVIDENCE_BYTES, publish_full_audit_success


def unpack(archive, destination):
    with ZipFile(io.BytesIO(archive)) as bundle:
        entries = bundle.infolist()
        if not entries or len(entries) > 256:
            raise ValueError("invalid evidence archive entry count")
        if sum(entry.file_size for entry in entries) > MAX_EVIDENCE_BYTES:
            raise ValueError("expanded evidence archive exceeds the allowed size")
        paths = set()
        for entry in entries:
            name = entry.filename.rstrip("/")
            path = PurePosixPath(name)
            mode = stat.S_IFMT(entry.external_attr >> 16)
            expected_mode = stat.S_IFDIR if entry.is_dir() else stat.S_IFREG
            if (entry.orig_filename != entry.filename
                    or not name or name != path.as_posix() or path.is_absolute()
                    or ".." in path.parts or "\\" in name or ":" in name
                    or not name.isprintable() or path in paths
                    or mode not in (0, expected_mode)):
                raise ValueError("evidence archive contains an unsafe or duplicate path")
            paths.add(path)
        bundle.extractall(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--metadata", required=True, type=Path)
    parser.add_argument("--api-root")
    parser.add_argument("--repository")
    parser.add_argument("--pr", type=int)
    parser.add_argument("--evidence-url")
    args = parser.parse_args()
    publish_inputs = (args.api_root, args.repository, args.pr, args.evidence_url)
    if any(value is not None for value in publish_inputs) and not all(publish_inputs):
        parser.error("publishing requires --api-root, --repository, --pr and --evidence-url")

    try:
        with args.archive.open("rb") as source:
            archive = source.read(MAX_EVIDENCE_BYTES + 1)
        if len(archive) > MAX_EVIDENCE_BYTES:
            raise ValueError("evidence archive exceeds the allowed size")

        token = os.environ.pop("GALACTIC_CHAOS_STATUS_TOKEN", "")
        metadata = args.metadata.read_bytes()
        receipt = json.loads(metadata)
        archive_sha = hashlib.sha256(archive).hexdigest()
        if not isinstance(receipt, dict) or receipt.get("archive_sha256") != archive_sha:
            raise ValueError("archive SHA-256 does not match the trusted run receipt")
        if all(publish_inputs) and (
            receipt.get("repository") != args.repository
            or type(receipt.get("pr")) is not int or receipt["pr"] != args.pr
        ):
            raise ValueError("trusted run receipt does not match the repository and PR")
        with tempfile.TemporaryDirectory(prefix="gc-audit-validation-") as temporary:
            directory = Path(temporary)
            evidence = directory / "evidence"
            evidence.mkdir()
            unpack(archive, evidence)
            metadata_path = directory / "metadata.json"
            metadata_path.write_bytes(metadata)
            validator = Path(__file__).with_name("validate-outcome-evidence.py")
            subprocess.run(
                [sys.executable, str(validator), "--bundle", str(evidence),
                 "--metadata", str(metadata_path)],
                check=True,
                stdout=sys.stderr if all(publish_inputs) else None,
            )

        if all(publish_inputs):
            result = publish_full_audit_success(
                args.api_root, args.repository, args.pr, receipt["head"], args.evidence_url,
                archive_sha, token,
            )
            print(json.dumps(result))
    except (OSError, ValueError, BadZipFile, subprocess.CalledProcessError, AuditPublishError) as error:
        parser.exit(1, f"audit validation job: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
