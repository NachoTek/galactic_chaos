#!/usr/bin/env python3
"""Select review evidence from a private full-audit worker run."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import stat
from zipfile import ZIP_DEFLATED, ZipFile

from audit_evidence import NESTED_FILES, VIEW_NAME
from plasma_pace_analysis import ADVANCE_PREFIX, PUBLICATION_PREFIX, WORLD_PREFIX


MAX_FILE = 32 * 1024 * 1024
CHECK_LINES = re.compile(
    r"^\s*(?:\d+/\d+ Test\s+#|\d+% tests passed|Total Test time|Launching )"
    r"|: expected .*?, got .+$"
)


def read_regular(root, relative):
    path = root / relative
    if path.resolve(strict=True) != path or not stat.S_ISREG(path.lstat().st_mode):
        raise ValueError(f"{relative} must be a regular file under the private run")
    with path.open("rb") as source:
        content = source.read(MAX_FILE + 1)
    if len(content) > MAX_FILE:
        raise ValueError(f"{relative} exceeds the staging limit")
    return content


def proof_lines(raw, relative, pattern):
    lines = read_regular(raw, relative).decode("utf-8").splitlines()
    return "".join(line + "\n" for line in lines if pattern.search(line))


def stage(raw, archive):
    policy = Path(__file__).resolve().parents[1] / "verification.json"
    profiles = json.loads(policy.read_text())["profiles"]
    nested = raw / "nested"
    runs = sorted(path for path in nested.iterdir() if re.fullmatch(r"\d{8}T\d{6}Z", path.name))
    if len(runs) != 1:
        raise ValueError("expected exactly one staged nested Plasma run")
    run = runs[0].relative_to(raw).as_posix()
    summary = read_regular(raw, run + "/summary.txt").decode()
    summary = re.sub(r"(?m)^evidence: .*", "evidence: " + run, summary)
    summary = summary.replace("/src/", "")
    views = [line.split()[0] for line in read_regular(raw, run + "/views.txt").decode().splitlines()
             if line.strip()]
    if len(views) != 2 or len(set(views)) != 2 or not all(VIEW_NAME.fullmatch(view) for view in views):
        raise ValueError("expected evidence for two distinct nested views")

    with ZipFile(archive, "x", compression=ZIP_DEFLATED) as output:
        output.writestr("worker.json", read_regular(raw, "worker.json"))
        for group in profiles.values():
            for check in group["checks"]:
                name = check["id"] + ".log"
                if check["command"][2] == "nested":
                    proof = summary
                else:
                    proof = proof_lines(raw, name, CHECK_LINES)
                    proof = re.sub(r"/tmp/gc-viewer-[A-Za-z0-9_-]+/", "<test-layout>/", proof)
                output.writestr(name, proof)
        output.writestr(run + "/summary.txt", summary)
        captures = [f"real-seam-{view}.png" for view in views]
        for name in (*NESTED_FILES, *captures):
            if name == "summary.txt":
                continue
            relative = run + "/" + name
            data = read_regular(raw, relative)
            if name == captures[0]:
                output.writestr("preview.png", data)
            output.writestr(relative, data)
        traces = re.compile(
            r"^(?:" + "|".join(map(re.escape, (ADVANCE_PREFIX, PUBLICATION_PREFIX, WORLD_PREFIX)))
            + r")[0-9eE.+ -]+$"
        )
        output.writestr(run + "/pace/service.log", proof_lines(raw, run + "/worldservice.log", traces))
        output.writestr(
            run + "/pace/settings-probe.log",
            proof_lines(raw, run + "/settings-probe.log", re.compile(r"^Totals: ")),
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--private-output", required=True, type=Path)
    parser.add_argument("--archive", required=True, type=Path)
    args = parser.parse_args()
    os.umask(0o077)
    try:
        with args.archive.open("xb") as destination:
            try:
                # A failed staging attempt must leave no usable archive.
                stage(args.private_output.resolve(strict=True), destination)
            except (OSError, ValueError):
                args.archive.unlink()
                raise
        with args.archive.open("rb") as archive:
            print(hashlib.file_digest(archive, "sha256").hexdigest())
    except (OSError, ValueError) as error:
        parser.exit(1, f"stage audit evidence: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
