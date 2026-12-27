#!/usr/bin/env python3
"""Run the trusted verification lanes in a local Linux sandbox."""

import argparse
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import tarfile


POLICY_ROOT = Path(__file__).resolve().parents[1]
HARNESS_FILES = (
    "activation-views.py", "analyze-plasma-pace.py", "capture-motion.py",
    "check-motion.py", "check-real-seam.py", "check-slicing.py", "image-overlap.py",
    "image-world-overlap.py", "installed-import-probe.qml", "nested-plasma-check.sh",
    "output-probe.qml", "plasma_capture.py", "plasma_pace_analysis.py",
    "plasma-pace-monitor.py", "probe-worldservice.py", "real-seam-crossing.py",
    "settings-probe.qml", "verify-outcomes.sh", "verify-viewer.py",
    "viewer/layouts/baseline-dual-1080p.json",
)
WRITABLE_PATHS = {
    ".verification": "verification",
    "runtime/build": "build",
    "runtime/stage": "stage",
}


def git(repository, *args):
    return ["git", "--no-replace-objects", "-C", str(repository), *args]


def stage_source(repository, head, destination):
    object_type = subprocess.check_output(git(repository, "cat-file", "-t", head), text=True)
    if object_type.strip() != "commit":
        raise ValueError("tested head must identify a commit object")
    paths = subprocess.check_output(git(repository, "ls-tree", "-rz", "--name-only", head))
    attributes = subprocess.check_output(
        git(repository, "check-attr", f"--source={head}", "-z", "--stdin",
            "export-ignore", "export-subst"), input=paths,
    )
    if any(value not in (b"unspecified", b"unset") for value in attributes.split(b"\0")[2::3]):
        raise ValueError("tested head uses attributes that change the source archive")
    with subprocess.Popen(git(repository, "archive", "--format=tar", head),
                          stdout=subprocess.PIPE) as archive:
        with tarfile.open(fileobj=archive.stdout, mode="r|") as source:
            source.extractall(destination, filter="data")
        if archive.wait() != 0:
            raise ValueError("could not archive the tested head")

    runtime = destination / "runtime"
    if runtime.is_symlink() or not runtime.is_dir():
        raise ValueError("tested head requires a runtime directory")
    for relative in (*WRITABLE_PATHS, "runtime/evidence"):
        (destination / relative).mkdir()


def sandbox(source, output, head):
    identity = output / "sandbox-identity"
    identity.mkdir()
    uid, gid = os.getuid(), os.getgid()
    (identity / "passwd").write_text(f"audit:x:{uid}:{gid}:Audit worker:/tmp:/usr/bin/bash\n")
    (identity / "group").write_text(f"audit:x:{gid}:\n")
    (identity / "nsswitch.conf").write_text("passwd: files\ngroup: files\nhosts: files\n")
    command = [
        "bwrap", "--unshare-all", "--unshare-user", "--disable-userns", "--die-with-parent", "--new-session",
        "--cap-drop", "ALL", "--hostname", "galactic-chaos-audit", "--ro-bind", "/usr", "/usr",
        "--symlink", "usr/bin", "/bin", "--symlink", "usr/bin", "/sbin",
        "--symlink", "usr/lib", "/lib", "--symlink", "usr/lib", "/lib64",
        "--proc", "/proc", "--dev", "/dev", "--tmpfs", "/tmp",
        "--perms", "1777", "--dir", "/tmp/.X11-unix",
        "--dir", "/var", "--symlink", "/tmp", "/var/tmp", "--dir", "/run",
        "--ro-bind", "/etc/fonts", "/etc/fonts", "--ro-bind", "/etc/xdg", "/etc/xdg",
        "--ro-bind", str(identity / "passwd"), "/etc/passwd",
        "--ro-bind", str(identity / "group"), "/etc/group",
        "--ro-bind", str(identity / "nsswitch.conf"), "/etc/nsswitch.conf",
        "--ro-bind", str(source), "/src", "--dir", "/policy/runtime",
        "--chdir", "/src", "--clearenv", "--setenv", "PATH", "/usr/bin",
        "--setenv", "LANG", "C.UTF-8", "--setenv", "LIBGL_ALWAYS_SOFTWARE", "1",
        "--setenv", "__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json",
        "--setenv", "GC_VERIFICATION_HEAD", head,
    ]
    for name in HARNESS_FILES:
        command.extend(("--ro-bind", str(POLICY_ROOT / "runtime" / name), "/policy/runtime/" + name))
    for relative, name in WRITABLE_PATHS.items():
        directory = output / name
        directory.mkdir()
        command.extend(("--bind", str(directory), "/src/" + relative))
    return command


def run_lanes(command, profiles, output, render_devices):
    checks = []
    for profile, group in profiles.items():
        for check in group["checks"]:
            lane = check["command"]
            if len(lane) < 3 or lane[:2] != ["bash", "runtime/verify-outcomes.sh"]:
                raise ValueError(f"unsupported trusted command for {check['id']}")
            log = output / (check["id"] + ".log")
            evidence = output / ("nested" if lane[2] == "nested" else check["id"] + "-private")
            evidence.mkdir()
            mounts = ["--bind", str(evidence), "/src/runtime/evidence"]
            if lane[2] == "nested" and render_devices:
                for device in render_devices:
                    mounts.extend(("--dev-bind", str(device), str(device)))
                mounts.extend(("--ro-bind", "/sys", "/sys",
                               "--ro-bind-try", "/run/udev/data", "/run/udev/data",
                               "--unsetenv", "LIBGL_ALWAYS_SOFTWARE",
                               "--unsetenv", "__EGL_VENDOR_LIBRARY_FILENAMES"))
            with log.open("xb") as transcript:
                try:
                    result = subprocess.run(
                        [*command, *mounts, "/usr/bin/bash", "/policy/runtime/verify-outcomes.sh", *lane[2:]],
                        stdin=subprocess.DEVNULL, stdout=transcript, stderr=subprocess.STDOUT,
                        timeout=check["timeout"], check=False,
                    )
                    status = "passed" if result.returncode == 0 else "failed"
                    exit_code = result.returncode
                except subprocess.TimeoutExpired:
                    status = "timeout"
                    exit_code = None
            checks.append({
                "id": check["id"], "profile": profile, "status": status,
                "exit_code": exit_code, "log": log.name,
            })
            print(f"{status.upper()} {check['id']}", flush=True)
    return checks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", required=True, type=Path)
    parser.add_argument("--head", required=True)
    parser.add_argument("--run-id", required=True)
    parser.add_argument("--private-output", required=True, type=Path)
    parser.add_argument("--render-node", type=Path)
    parser.add_argument("--render-support-device", type=Path, action="append", default=[])
    args = parser.parse_args()
    if not re.fullmatch(r"[0-9a-f]{40}", args.head):
        parser.error("--head must be a full lowercase Git commit SHA")
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,127}", args.run_id):
        parser.error("invalid run ID")
    if os.getuid() == 0:
        parser.error("the audit worker requires an unprivileged user")
    if args.render_support_device and args.render_node is None:
        parser.error("--render-support-device requires --render-node")
    os.umask(0o077)
    try:
        render_devices = []
        if args.render_node is not None:
            render_node = args.render_node.resolve(strict=True)
            info = render_node.stat()
            if (render_node.parent != Path("/dev/dri")
                    or not re.fullmatch(r"renderD\d+", render_node.name)
                    or not stat.S_ISCHR(info.st_mode)
                    or os.major(info.st_rdev) != 226 or os.minor(info.st_rdev) < 128):
                raise ValueError("--render-node must identify a DRM render device")
            render_devices.append(render_node)
        for configured in args.render_support_device:
            device = configured.resolve(strict=True)
            if (device.parent != Path("/dev")
                    or not re.fullmatch(r"nvidia(?:\d+|ctl|-uvm|-modeset)", device.name)
                    or not stat.S_ISCHR(device.stat().st_mode)):
                raise ValueError("--render-support-device must identify an NVIDIA render dependency")
            render_devices.append(device)
        output = args.private_output.absolute()
        output.mkdir(mode=0o700)
        source = output / "source"
        source.mkdir()
        policy_bytes = (POLICY_ROOT / "verification.json").read_bytes()
        policy = json.loads(policy_bytes)
        stage_source(args.repository, args.head, source)
        if (source / "verification.json").read_bytes() != policy_bytes:
            raise ValueError("tested head changed verification.json relative to the trusted policy")
        checks = run_lanes(sandbox(source, output, args.head), policy["profiles"], output, render_devices)
        result = {"head": args.head, "run_id": args.run_id, "checks": checks}
        (output / "worker.json").write_text(json.dumps(result, indent=2) + "\n")
    except (OSError, ValueError, tarfile.TarError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"audit worker: {error}\n")
    return 0 if all(check["status"] == "passed" for check in checks) else 1


if __name__ == "__main__":
    raise SystemExit(main())
