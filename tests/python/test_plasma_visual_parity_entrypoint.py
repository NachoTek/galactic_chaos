"""Shell-entrypoint contracts for runtime/plasma-visual-parity.sh.

These tests drive the real shell entrypoint with lightweight command stubs.
They never start Plasma, a Wayland compositor, a GPU renderer or a build.
"""
from __future__ import annotations

import json
import os
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HARNESS = ROOT / "runtime" / "plasma-visual-parity.sh"

FAKE_DBUS_RUN_SESSION = r"""#!/usr/bin/env bash
set -u
run=""
prev=""
for arg in "$@"; do
    if [[ $prev == "--child" ]]; then
        run=$arg
        break
    fi
    prev=$arg
done
[[ -n $run ]] || run=unknown
logdir=${FAKE_CAPTURE_DIR:?}
env -0 | tr '\0' '\n' | LC_ALL=C sort > "$logdir/dbus-env-$run.txt"
(
    env -0 | tr '\0' '\n' | LC_ALL=C sort > "$logdir/helper-env-$run.tmp"
    for name in HOME XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME \
                XDG_STATE_HOME XDG_RUNTIME_DIR TMPDIR; do
        stat -c '%a' "${!name}" >> "$logdir/dir-modes-$run.txt"
    done
    find "$XDG_DATA_HOME/dbus-1/services" -maxdepth 1 \
        \( -type f -o -type l \) -printf '%f\n' 2>/dev/null \
        | LC_ALL=C sort > "$logdir/services-$run.txt"
    readlink "$XDG_DATA_HOME/plasma" > "$logdir/plasma-link-$run.txt" \
        2>/dev/null || true
    printf '%s\n' "$$" > "$logdir/helper-pid-$run.txt"
    mv "$logdir/helper-env-$run.tmp" "$logdir/helper-env-$run.txt"
    if [[ ${FAKE_DBUS_NONDUMPABLE:-0} == 1 ]]; then
        exec "${REAL_PYTHON:?}" -c '
import ctypes, os, signal, socket, sys, time
libc = ctypes.CDLL(None, use_errno=True)
if libc.prctl(4, 0, 0, 0, 0) != 0:
    raise SystemExit("PR_SET_DUMPABLE failed")
os.setpgid(0, 0)
if os.getpgrp() == os.getsid(0):
    raise SystemExit("helper did not leave the session group")
signal.signal(signal.SIGTERM, signal.SIG_IGN)
server = socket.socket(socket.AF_UNIX)
server.bind(os.path.join(os.environ["XDG_RUNTIME_DIR"],
                         os.environ["WAYLAND_DISPLAY"]))
server.listen(1)
ready = os.path.join(os.environ["FAKE_CAPTURE_DIR"],
                     "nondumpable-ready-" + sys.argv[1] + ".txt")
with open(ready, "w") as handle:
    handle.write(str(os.getpid()))
while True:
    time.sleep(1)
' "$run"
    fi
    if [[ ${FAKE_DBUS_ESCAPE:-0} == 1 ]]; then
        exec setsid bash -c \
            'printf "%s\n" "$$" > "$FAKE_CAPTURE_DIR/helper-pid-$1.txt"; exec sleep 30' \
            _ "$run"
    fi
    exec sleep 30
) &
for _ in $(seq 1 100); do
    [[ -s "$logdir/helper-env-$run.txt" ]] && break
    sleep 0.02
done
if [[ ${FAKE_DBUS_NONDUMPABLE:-0} == 1 ]]; then
    for _ in $(seq 1 100); do
        [[ -s "$logdir/nondumpable-ready-$run.txt" ]] && break
        sleep 0.02
    done
fi
if [[ ${FAKE_DBUS_SOCKET_HOLDER:-0} == 1 ]]; then
    socket_path="$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
    env -u XDG_RUNTIME_DIR setsid "${REAL_PYTHON:?}" -c '
import os, socket, sys, time
server = socket.socket(socket.AF_UNIX)
server.bind(sys.argv[1])
server.listen(1)
with open(os.path.join(os.environ["FAKE_CAPTURE_DIR"],
                       "socket-holder-" + sys.argv[2] + ".pid"), "w") as f:
    f.write(str(os.getpid()))
while True:
    time.sleep(1)
' "$socket_path" "$run" &
    for _ in $(seq 1 100); do
        [[ -s "$logdir/socket-holder-$run.pid" ]] && break
        sleep 0.02
    done
fi
if [[ ${FAKE_DBUS_MODE:-exit} == hold ]]; then
    sleep 30
fi
exit 0
"""

FAKE_CMAKE = r"""#!/usr/bin/env bash
prefix=""
args=("$@")
for ((i = 0; i < ${#args[@]}; ++i)); do
    if [[ ${args[i]} == "--prefix" ]] && (( i + 1 < ${#args[@]} )); then
        prefix=${args[i + 1]}
    fi
done
[[ -n $prefix ]] || exit 64
mkdir -p "$prefix/bin"
cat > "$prefix/bin/galactic-chaos-worldservice" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod +x "$prefix/bin/galactic-chaos-worldservice"
"""

FAKE_PYTHON = r"""#!/usr/bin/env bash
if [[ ${FAKE_REAP_FAIL:-0} == 1 && ${1:-} == - && $# -ge 3 ]]; then
    echo "424242"
    exit 1
fi
for arg in "$@"; do
    case "$arg" in
        */runtime/check-plasma-parity.py)
            echo "RESULT: PASS 1/1"
            exit 0
            ;;
    esac
done
exec "${REAL_PYTHON:?}" "$@"
"""

FAKE_VERSION_PROBE = r"""#!/usr/bin/env bash
name=${0##*/}
if [[ ${1:-} == --version ]]; then
    if [[ ${QT_QPA_PLATFORM:-} != offscreen \
          || -n ${DISPLAY:-} || -n ${WAYLAND_DISPLAY:-} \
          || -n ${DBUS_SESSION_BUS_ADDRESS:-} \
          || -n ${DBUS_STARTER_ADDRESS:-} || -n ${DBUS_STARTER_BUS_TYPE:-} \
          || -n ${QML_IMPORT_PATH:-} || -n ${QML2_IMPORT_PATH:-} \
          || -n ${KDE_FULL_SESSION:-} || -n ${XDG_CURRENT_DESKTOP:-} \
          || -n ${XDG_SESSION_TYPE:-} ]]; then
        echo "$name: version probe was not isolated offscreen" >&2
        exit 1
    fi
    if [[ -n ${FAKE_PROBE_LOG:-} ]]; then
        printf '%s HOME=%s XDG_RUNTIME_DIR=%s QT_QPA_PLATFORM=%s DISPLAY=%s\n' \
            "$name" "${HOME-}" "${XDG_RUNTIME_DIR-}" \
            "${QT_QPA_PLATFORM-}" "${DISPLAY-}" >> "$FAKE_PROBE_LOG"
    fi
    if [[ $name == kwin_wayland ]]; then
        echo 'kwin 6.8.4'
    else
        echo 'plasmashell 6.8.4'
    fi
    exit 0
fi
exit 0
"""

def write_executable(path: Path, text: str) -> None:
    path.write_text(text, encoding="utf-8")
    path.chmod(0o755)


def env_map(path: Path) -> dict[str, str]:
    values: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        name, _, value = line.partition("=")
        values[name] = value
    return values


class EntrypointTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.bin = self.base / "bin"
        self.bin.mkdir()
        self.captures = self.base / "captures"
        self.captures.mkdir()
        self.tmpdir = self.base / "tmp"
        self.tmpdir.mkdir()
        self.build = self.base / "build"
        self.build.mkdir()
        self.refs = self.base / "references"
        self.refs.mkdir()
        (self.refs / "frames.sha256").write_text("", encoding="utf-8")
        self.evidence = self.base / "evidence"
        self.probe_log = self.base / "host-probe.log"
        write_executable(self.bin / "cmake", FAKE_CMAKE)
        write_executable(self.bin / "dbus-run-session", FAKE_DBUS_RUN_SESSION)
        write_executable(self.bin / "python3", FAKE_PYTHON)
        write_executable(self.bin / "kwin_wayland", FAKE_VERSION_PROBE)
        write_executable(self.bin / "plasmashell", FAKE_VERSION_PROBE)
        write_executable(
            self.bin / "lscpu",
            "#!/usr/bin/env bash\necho 'Model name: Fake CPU'\n",
        )

    def environment(self, **extra: str) -> dict[str, str]:
        env = dict(os.environ)
        env["PATH"] = f"{self.bin}:{env['PATH']}"
        env["TMPDIR"] = str(self.tmpdir)
        env["REAL_PYTHON"] = sys.executable
        env["FAKE_CAPTURE_DIR"] = str(self.captures)
        env["FAKE_PROBE_LOG"] = str(self.probe_log)
        env["HOME"] = str(self.base / "live-home")
        env["XDG_RUNTIME_DIR"] = str(self.base / "live-run")
        env["XDG_CONFIG_HOME"] = str(self.base / "live-config")
        env["XDG_DATA_HOME"] = str(self.base / "live-data")
        env["XDG_CACHE_HOME"] = str(self.base / "live-cache")
        env["XDG_STATE_HOME"] = str(self.base / "live-state")
        env["DISPLAY"] = ":99"
        env["WAYLAND_DISPLAY"] = "live-wayland"
        env["DBUS_SESSION_BUS_ADDRESS"] = "unix:path=/live/bus"
        env["DBUS_STARTER_ADDRESS"] = "unix:path=/live/starter"
        env["DBUS_STARTER_BUS_TYPE"] = "session"
        env["QML_IMPORT_PATH"] = "/live/qml"
        env["QML2_IMPORT_PATH"] = "/live/qml2"
        env["KDEHOME"] = str(self.base / "live-kde")
        env.update(extra)
        return env

    def command(self, *extra: str) -> list[str]:
        return [
            "bash", str(HARNESS), str(self.build), str(self.evidence),
            "--references", str(self.refs), *extra,
        ]

    def run_harness(self, *extra: str, env=None, timeout: int = 30):
        return subprocess.run(
            self.command(*extra),
            capture_output=True,
            text=True,
            timeout=timeout,
            env=env or self.environment(),
        )

    def private_roots(self) -> list[Path]:
        return sorted(self.tmpdir.glob("gc-parity.*"))

    def wait_for_pid_file(self, path: Path, timeout: float = 10.0) -> int:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if path.exists():
                text = path.read_text(encoding="utf-8").strip()
                if text:
                    return int(text)
            time.sleep(0.05)
        self.fail(f"timed out waiting for {path}")

    def assert_pid_gone(self, pid: int, timeout: float = 10.0) -> None:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            proc = Path(f"/proc/{pid}")
            if not proc.exists():
                return
            try:
                stat = (proc / "stat").read_text(encoding="utf-8")
                state = stat.rsplit(") ", 1)[1].split()[0]
            except (OSError, IndexError):
                return
            if state == "Z":
                return
            time.sleep(0.05)
        self.fail(f"process {pid} survived teardown")

    def assert_isolated_host_probes(self) -> None:
        entries = {}
        for line in self.probe_log.read_text(encoding="utf-8").splitlines():
            parts = line.split()
            entries[parts[0]] = dict(part.split("=", 1) for part in parts[1:])
        for name in ("kwin_wayland", "plasmashell"):
            self.assertIn(name, entries)
            fields = entries[name]
            self.assertEqual(fields.get("QT_QPA_PLATFORM"), "offscreen")
            self.assertTrue(
                fields.get("HOME", "").endswith("/host-probe/home"), fields
            )
            self.assertFalse(
                fields.get("HOME", "").startswith(str(self.base / "live-home")),
                fields,
            )
            self.assertTrue(
                fields.get("XDG_RUNTIME_DIR", "").endswith("/host-probe/run"),
                fields,
            )
            self.assertFalse(
                fields.get("XDG_RUNTIME_DIR", "").startswith(
                    str(self.base / "live-run")
                ),
                fields,
            )
            self.assertEqual(fields.get("DISPLAY"), "")

    def test_rejects_nonempty_evidence_without_touching_it(self) -> None:
        self.evidence.mkdir()
        stale = self.evidence / "stale.txt"
        stale.write_text("keep me\n", encoding="utf-8")
        marker = self.base / "cmake-ran"
        write_executable(
            self.bin / "cmake",
            "#!/usr/bin/env bash\n"
            f"touch {marker}\n"
            "exit 1\n",
        )
        result = self.run_harness("--case", "survey")
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertRegex(
            (result.stdout + result.stderr).lower(),
            r"reuse|non-empty|fresh",
        )
        self.assertEqual(stale.read_text(encoding="utf-8"), "keep me\n")
        self.assertFalse(marker.exists())
        self.assertFalse((self.evidence / "install.log").exists())

    def test_private_environment_exists_before_bus_and_reaps_helpers(self) -> None:
        # Existing empty evidence is fresh and may be used.
        self.evidence.mkdir()
        result = self.run_harness("--case", "survey,lifecycle")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("RESULT: PASS", result.stdout)
        self.assert_isolated_host_probes()
        host = (self.evidence / "host.txt").read_text(encoding="utf-8")
        self.assertIn("kwin 6.8.4", host)
        self.assertIn("plasmashell 6.8.4", host)

        home_by_run = {}
        runtime_by_run = {}
        for run in ("survey", "lifecycle"):
            dbus_env = env_map(self.captures / f"dbus-env-{run}.txt")
            helper_env = env_map(self.captures / f"helper-env-{run}.txt")
            for env in (dbus_env, helper_env):
                for name in (
                    "DISPLAY", "DBUS_SESSION_BUS_ADDRESS", "DBUS_STARTER_ADDRESS",
                    "DBUS_STARTER_BUS_TYPE", "QML_IMPORT_PATH",
                    "QML2_IMPORT_PATH", "KDEHOME",
                ):
                    self.assertNotIn(name, env)
                self.assertEqual(env.get("WAYLAND_DISPLAY"), "gc-parity")
                self.assertNotEqual(env.get("WAYLAND_DISPLAY"), "live-wayland")
                self.assertNotEqual(env.get("HOME"), str(self.base / "live-home"))
                self.assertNotEqual(
                    env.get("XDG_RUNTIME_DIR"), str(self.base / "live-run")
                )
                self.assertNotEqual(
                    env.get("XDG_CONFIG_HOME"), str(self.base / "live-config")
                )
                self.assertNotEqual(
                    env.get("XDG_DATA_HOME"), str(self.base / "live-data")
                )
                self.assertNotEqual(
                    env.get("XDG_CACHE_HOME"), str(self.base / "live-cache")
                )
                self.assertNotEqual(
                    env.get("XDG_STATE_HOME"), str(self.base / "live-state")
                )
                self.assertIn(f"/work-{run}/home", env.get("HOME", ""))
                self.assertIn(f"/work-{run}/run", env.get("XDG_RUNTIME_DIR", ""))
                self.assertIn(f"/work-{run}/config", env.get("XDG_CONFIG_HOME", ""))
                self.assertIn(f"/work-{run}/data", env.get("XDG_DATA_HOME", ""))
                self.assertIn(f"/work-{run}/cache", env.get("XDG_CACHE_HOME", ""))
                self.assertIn(f"/work-{run}/state", env.get("XDG_STATE_HOME", ""))
                self.assertIn(f"/work-{run}/tmp", env.get("TMPDIR", ""))
                self.assertEqual(env.get("XDG_CONFIG_DIRS"), "/etc/xdg")
                self.assertEqual(
                    env.get("XDG_DATA_DIRS"), "/usr/local/share:/usr/share"
                )
            modes = (
                self.captures / f"dir-modes-{run}.txt"
            ).read_text(encoding="utf-8").splitlines()
            self.assertEqual(modes, ["700"] * 7)
            services = (
                self.captures / f"services-{run}.txt"
            ).read_text(encoding="utf-8").splitlines()
            if Path(
                "/usr/share/dbus-1/services/org.kde.ActivityManager.service"
            ).exists():
                self.assertIn("org.kde.ActivityManager.service", services)
            self.assertTrue(
                (self.captures / f"plasma-link-{run}.txt")
                .read_text(encoding="utf-8")
                .strip()
                .endswith("/stage/share/plasma")
            )
            home_by_run[run] = dbus_env["HOME"]
            runtime_by_run[run] = dbus_env["XDG_RUNTIME_DIR"]
            helper_pid = int(
                (self.captures / f"helper-pid-{run}.txt").read_text().strip()
            )
            self.assert_pid_gone(helper_pid)
            teardown = self.evidence / "runs" / run / "teardown.txt"
            self.assertTrue(teardown.exists(), teardown)
            proof = teardown.read_text(encoding="utf-8")
            self.assertIn("PASS teardown: no private processes remain", proof)
            self.assertIn(
                "PASS teardown: private Wayland socket released", proof
            )
            self.assertIn("RESULT: PASS", proof)
            self.assertIn(
                "PASS teardown: no private processes remain",
                (self.evidence / "teardown.txt").read_text(encoding="utf-8"),
            )
            plan = json.loads(
                (self.evidence / "runs" / run / "plan.json").read_text(
                    encoding="utf-8"
                )
            )
            self.assertNotIn("late_join_activate_tick", plan)
        self.assertNotEqual(home_by_run["survey"], home_by_run["lifecycle"])
        self.assertNotEqual(
            runtime_by_run["survey"], runtime_by_run["lifecycle"]
        )
        self.assertEqual(self.private_roots(), [])

    def test_signal_interrupt_reaps_session_and_keeps_teardown_evidence(self) -> None:
        env = self.environment(FAKE_DBUS_MODE="hold")
        proc = subprocess.Popen(
            self.command("--case", "survey"),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        try:
            helper_pid = self.wait_for_pid_file(
                self.captures / "helper-pid-survey.txt"
            )
            # Wait until the fake bus session is established and sleeping.
            time.sleep(0.3)
            proc.send_signal(signal.SIGTERM)
            stdout, stderr = proc.communicate(timeout=20)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.communicate(timeout=5)
        self.assertNotEqual(proc.returncode, 0, stdout + stderr)
        self.assert_pid_gone(helper_pid)
        teardown = self.evidence / "runs" / "survey" / "teardown.txt"
        self.assertTrue(teardown.exists(), stdout + stderr)
        proof = teardown.read_text(encoding="utf-8")
        self.assertIn("PASS teardown: no private processes remain", proof)
        self.assertIn("PASS teardown: private Wayland socket released", proof)
        self.assertIn("RESULT: PASS", proof)
        self.assertTrue((self.evidence / "summary.txt").exists())
        self.assertIn("FAIL", (self.evidence / "summary.txt").read_text())
        roots = self.private_roots()
        self.assertTrue(roots, "failed/interrupted run must retain its private root")
        self.assertIn("private root preserved", stdout + stderr)

    def test_teardown_failure_is_retained_and_aborts_remaining_runs(self) -> None:
        env = self.environment(FAKE_DBUS_SOCKET_HOLDER="1")

        def stop_holder() -> None:
            path = self.captures / "socket-holder-survey.pid"
            if not path.exists():
                return
            try:
                pid = int(path.read_text(encoding="utf-8").strip())
            except ValueError:
                return
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass

        self.addCleanup(stop_holder)
        result = self.run_harness("--case", "survey,lifecycle", env=env)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue(
            (self.captures / "socket-holder-survey.pid").exists(),
            result.stdout + result.stderr,
        )
        teardown = self.evidence / "runs" / "survey" / "teardown.txt"
        self.assertTrue(teardown.exists(), result.stdout + result.stderr)
        proof = teardown.read_text(encoding="utf-8")
        self.assertIn("FAIL teardown: private Wayland socket still held", proof)
        self.assertIn("RESULT: FAIL", proof)
        self.assertFalse((self.captures / "dbus-env-lifecycle.txt").exists())
        self.assertTrue(self.private_roots())
        self.assertIn("private root preserved", result.stdout + result.stderr)
        summary = (self.evidence / "summary.txt").read_text(encoding="utf-8")
        self.assertIn("FAIL", summary)
        helper_pid = int(
            (self.captures / "helper-pid-survey.txt").read_text().strip()
        )
        self.assert_pid_gone(helper_pid)

    def test_escaped_private_helper_is_reaped_without_broad_kill(self) -> None:
        env = self.environment(FAKE_DBUS_ESCAPE="1")
        # An unrelated process in the live environment must not be signalled.
        live = subprocess.Popen(["sleep", "30"], env=self.environment())

        def stop_live() -> None:
            if live.poll() is None:
                live.kill()
            live.wait(timeout=5)

        self.addCleanup(stop_live)
        result = self.run_harness("--case", "survey", env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        escaped = int(
            (self.captures / "helper-pid-survey.txt").read_text().strip()
        )
        self.assert_pid_gone(escaped)
        self.assertIsNone(live.poll(), "teardown signalled outside the private runtime")
        teardown = self.evidence / "runs" / "survey" / "teardown.txt"
        proof = teardown.read_text(encoding="utf-8")
        self.assertIn("PASS teardown: no private processes remain", proof)
        self.assertIn("PASS teardown: private Wayland socket released", proof)
        self.assertIn("RESULT: PASS", proof)
        self.assertEqual(self.private_roots(), [])

    def test_nondumpable_helper_in_other_process_group_is_reaped(self) -> None:
        env = self.environment(FAKE_DBUS_NONDUMPABLE="1")
        live = subprocess.Popen(["sleep", "30"], env=self.environment())

        def stop_live() -> None:
            if live.poll() is None:
                live.kill()
            live.wait(timeout=5)

        self.addCleanup(stop_live)
        result = self.run_harness("--case", "survey", env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        ready = self.captures / "nondumpable-ready-survey.txt"
        self.assertTrue(ready.exists(), result.stdout + result.stderr)
        helper_pid = int(ready.read_text(encoding="utf-8").strip())

        def stop_helper() -> None:
            try:
                os.kill(helper_pid, signal.SIGKILL)
            except ProcessLookupError:
                pass

        self.addCleanup(stop_helper)
        self.assert_pid_gone(helper_pid)
        self.assertIsNone(
            live.poll(), "teardown signalled outside the private runtime"
        )
        teardown = self.evidence / "runs" / "survey" / "teardown.txt"
        proof = teardown.read_text(encoding="utf-8")
        self.assertIn("PASS teardown: no private processes remain", proof)
        self.assertIn("PASS teardown: private Wayland socket released", proof)
        self.assertIn("RESULT: PASS", proof)
        self.assertEqual(self.private_roots(), [])

    def test_reap_failure_propagates_and_retains_failed_root(self) -> None:
        env = self.environment(FAKE_REAP_FAIL="1")
        result = self.run_harness("--case", "survey,lifecycle", env=env)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        teardown = self.evidence / "runs" / "survey" / "teardown.txt"
        self.assertTrue(teardown.exists(), result.stdout + result.stderr)
        proof = teardown.read_text(encoding="utf-8")
        self.assertIn("FAIL teardown: leftover private processes remain", proof)
        self.assertIn("RESULT: FAIL", proof)
        self.assertFalse((self.captures / "dbus-env-lifecycle.txt").exists())
        self.assertTrue(self.private_roots())
        self.assertIn("private root preserved", result.stdout + result.stderr)
        summary = (self.evidence / "summary.txt").read_text(encoding="utf-8")
        self.assertIn("FAIL", summary)
        helper_pid = int(
            (self.captures / "helper-pid-survey.txt").read_text().strip()
        )
        self.assert_pid_gone(helper_pid)

    def test_root_deletion_failure_propagates_and_retains_failure_receipt(self) -> None:
        write_executable(self.bin / "rm", "#!/usr/bin/env bash\nexit 1\n")
        result = self.run_harness("--case", "survey")
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue(
            self.private_roots(),
            "failed root deletion must retain the private root",
        )
        teardown = self.evidence / "teardown.txt"
        self.assertTrue(teardown.exists(), result.stdout + result.stderr)
        proof = teardown.read_text(encoding="utf-8")
        self.assertIn("FAIL teardown: private root deletion failed", proof)
        self.assertIn("private root preserved", proof)
        self.assertIn("RESULT: FAIL", proof)
        self.assertIn("private root preserved", result.stdout + result.stderr)
        summary = (self.evidence / "summary.txt").read_text(encoding="utf-8")
        self.assertIn("FAIL", summary)

    def test_source_and_plan_drop_unused_late_join_activation_and_stale_pin_note(self) -> None:
        source = HARNESS.read_text(encoding="utf-8")
        self.assertNotIn("late_join_activate_tick", source)
        self.assertNotIn("once the coordinated opt-in QML property lands", source)


if __name__ == "__main__":
    unittest.main()
