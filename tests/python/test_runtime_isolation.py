"""Lightweight isolation and teardown checks for runtime entry points.

These tests stub the session bus and desktop processes. They assert the
private HOME/XDG environment exists before the bus starts, live display and
bus variables do not leak into it, and temporary roots are only removed after
the private process group and any escaped activated helpers are gone.
"""
from __future__ import annotations

import errno
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = ROOT / "runtime"

FAKE_DBUS = r"""#!/usr/bin/env bash
set -uo pipefail
log="${GC_TEST_DBUS_LOG:-}"
if [[ -n $log ]]; then
  {
    for name in HOME XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME \
                XDG_STATE_HOME XDG_RUNTIME_DIR WAYLAND_DISPLAY DISPLAY \
                DBUS_SESSION_BUS_ADDRESS DBUS_STARTER_ADDRESS \
                DBUS_STARTER_BUS_TYPE QML_IMPORT_PATH QML2_IMPORT_PATH \
                QT_QPA_PLATFORM; do
      if [[ -v $name ]]; then
        printf '%s=%s\n' "$name" "${!name}"
      else
        printf '%s=__UNSET__\n' "$name"
      fi
    done
    for name in HOME XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME \
                XDG_STATE_HOME XDG_RUNTIME_DIR; do
      value="${!name-}"
      if [[ -n $value && -d $value ]]; then
        printf 'DIR_%s=%s\n' "$name" "$(stat -c %a -- "$value")"
      else
        printf 'DIR_%s=MISSING\n' "$name"
      fi
    done
    if [[ -n ${XDG_DATA_HOME-} && -d $XDG_DATA_HOME/dbus-1/services ]]; then
      printf 'SERVICES=%s\n' "$(find "$XDG_DATA_HOME/dbus-1/services" \
        -maxdepth 1 \( -type f -o -type l \) -printf '%f\n' 2>/dev/null \
        | sort | paste -sd, -)"
    else
      printf 'SERVICES=__MISSING__\n'
    fi
    if [[ -L ${XDG_DATA_HOME-}/plasma ]]; then
      printf 'PLASMA_LINK=yes\n'
    else
      printf 'PLASMA_LINK=no\n'
    fi
  } > "$log"
fi
if [[ ${GC_TEST_DBUS_PARTIAL_VERDICT:-0} == 1 ]]; then
  printf '%s\0' GC_NEST_VERDICT_V1 CODE 0 \
    > "${GC_NEST_VERDICT_STATE:?}"
fi
if [[ ${GC_TEST_DBUS_EMPTY_VERDICT:-0} == 1 ]]; then
  printf '%s\0' GC_NEST_VERDICT_V1 CODE 0 CUR_PHASE "" PHASE_STARTED 0 END \
    > "${GC_NEST_VERDICT_STATE:?}"
fi
if [[ ${GC_TEST_DBUS_COMPLETE_VERDICT:-0} == 1 \
      && ${GC_TEST_DBUS_MODE:-exit} != exec ]]; then
  printf '%s\0' GC_NEST_VERDICT_V1 CODE 0 CUR_PHASE "" PHASE_STARTED 0 \
    PASS "mock completion: synthetic inner check" END \
    > "${GC_NEST_VERDICT_STATE:?}"
fi
if [[ ${GC_TEST_DBUS_BACKGROUND_HELPER:-0} == 1 ]]; then
  sleep 120 &
  child=$!
  printf '%s\n' "$child" > "${GC_TEST_DBUS_PIDFILE:?}"
  printf 'ready\n' > "${GC_TEST_DBUS_READY:?}"
fi
if [[ ${GC_TEST_DBUS_BIND_SOCKET:-0} == 1 ]]; then
  setsid env -u XDG_RUNTIME_DIR \
    python3 - "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" \
    "${GC_TEST_HOLDER_PIDFILE:?}" >/dev/null 2>&1 <<'PY' &
import os, socket, sys, time
server = socket.socket(socket.AF_UNIX)
server.bind(sys.argv[1])
server.listen(1)
with open(sys.argv[2], 'w') as handle:
    handle.write(str(os.getpid()))
while True:
    time.sleep(1)
PY
  for _ in $(seq 1 200); do
    [[ -s ${GC_TEST_HOLDER_PIDFILE:?} ]] && break
    sleep .01
  done
fi
if [[ ${GC_TEST_DBUS_TRACKED_SESSION:-0} == 1 ]]; then
  setsid bash -c '
      line=$(< "/proc/$$/stat") || exit 1
      rest=${line##*) }
      read -r -a fields <<< "$rest"
      session=${fields[3]:-}
      starttime=${fields[19]:-}
      [[ $session == "$$" ]] || exit 1
      [[ $starttime =~ ^[0-9]+$ ]] || exit 1
      printf "%s:%s\n" "$session" "$starttime" >> "$1" || exit 1
      shift
      exec "$@"
  ' bash "${GC_NEST_CHILD_SESSIONS:?}" \
    "${GC_TEST_TRACKED_PROGRAM:?}" \
    "${GC_TEST_TRACKED_PIDFILE:?}" "${GC_TEST_TRACKED_READY:?}" &
  for _ in $(seq 1 200); do
    [[ -s ${GC_TEST_TRACKED_READY:?} ]] && break
    sleep .01
  done
fi
mode="${GC_TEST_DBUS_MODE:-exit}"
case "$mode" in
  exit)
    exit "${GC_TEST_DBUS_EXIT:-0}"
    ;;
  exec)
    while (($#)); do
      if [[ $1 == -- ]]; then
        shift
        break
      fi
      shift
    done
    exec "$@"
    ;;
  orphan|spawn)
    if [[ ${GC_TEST_DBUS_ESCAPE:-0} == 1 ]]; then
      setsid sleep 120 &
    else
      sleep 120 &
    fi
    child=$!
    printf '%s\n' "$child" > "${GC_TEST_DBUS_PIDFILE:?}"
    printf '%s\n' "$child" > "${GC_TEST_DBUS_READY:?}"
    if [[ $mode == spawn ]]; then
      wait "$child"
    fi
    exit 0
    ;;
  nondumpable)
    python3 - "${GC_TEST_DBUS_PIDFILE:?}" "${GC_TEST_DBUS_READY:?}" <<'PY' &
import ctypes, os, signal, sys, time
libc = ctypes.CDLL(None, use_errno=True)
if libc.prctl(4, 0, 0, 0, 0) != 0:
    raise SystemExit('PR_SET_DUMPABLE failed')
signal.signal(signal.SIGTERM, signal.SIG_IGN)
with open(sys.argv[1], 'w') as handle:
    handle.write(str(os.getpid()))
with open(sys.argv[2], 'w') as handle:
    handle.write('ready')
while True:
    time.sleep(1)
PY
    for _ in $(seq 1 200); do
      [[ -s ${GC_TEST_DBUS_READY:?} ]] && break
      sleep .01
    done
    exit 0
    ;;
  *)
    echo "fake dbus-run-session: unknown mode $mode" >&2
    exit 2
    ;;
esac
"""

FAKE_CMAKE = r"""#!/usr/bin/env bash
set -euo pipefail
prefix=
while (($#)); do
  case "$1" in
    --prefix) prefix=$2; shift 2 ;;
    *) shift ;;
  esac
done
[[ -n $prefix ]]
mkdir -p "$prefix/bin" "$prefix/share/plasma"
printf '#!/bin/sh\nexit 0\n' > "$prefix/bin/galactic-chaos-worldservice"
chmod +x "$prefix/bin/galactic-chaos-worldservice"
"""


def write_executable(path: Path, content: str) -> None:
    path.write_text(content, encoding="utf-8")
    path.chmod(0o755)


def process_alive(pid: int) -> bool:
    stat = Path(f"/proc/{pid}/stat")
    try:
        text = stat.read_text(encoding="utf-8")
    except OSError:
        return False
    # A zombie is already dead even if its parent has not reaped it yet.
    tail = text.rsplit(")", 1)[1].strip()
    return not tail.startswith("Z ")


class RuntimeIsolationTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp_ctx = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp_ctx.cleanup)
        self.tmp = Path(self.tmp_ctx.name)
        self.bin = self.tmp / "bin"
        self.bin.mkdir()
        write_executable(self.bin / "dbus-run-session", FAKE_DBUS)
        write_executable(self.bin / "cmake", FAKE_CMAKE)
        version_stub = r"""#!/usr/bin/env bash
name=${0##*/}
if [[ ${1:-} == --version ]]; then
  if [[ ${QT_QPA_PLATFORM:-} != offscreen ]]; then
    echo "$name: could not connect to display" >&2
    exit 1
  fi
  if [[ -n ${GC_TEST_HOST_PROBE_LOG:-} ]]; then
    printf '%s HOME=%s XDG_RUNTIME_DIR=%s QT_QPA_PLATFORM=%s\n' \
      "$name" "${HOME:-}" "${XDG_RUNTIME_DIR:-}" "${QT_QPA_PLATFORM:-}" \
      >> "$GC_TEST_HOST_PROBE_LOG"
  fi
fi
echo "$name 6.8.4"
"""
        for name, body in {
            "kwin_wayland": version_stub,
            "plasmashell": version_stub,
            "lscpu": "#!/bin/sh\necho 'Model name: Fake CPU'\n",
        }.items():
            write_executable(self.bin / name, body)
        self.live = self.tmp / "live"
        for name in ("home", "config", "data", "cache", "state", "run"):
            (self.live / name).mkdir(parents=True, exist_ok=True)
        self.env_log = self.tmp / "bus-env.log"
        self.host_probe_log = self.tmp / "host-probe.log"
        self.pidfile = self.tmp / "child.pid"
        self.ready = self.tmp / "child.ready"
        self.env = os.environ.copy()
        self.env.update({
            "PATH": f"{self.bin}:{self.env.get('PATH', '')}",
            "HOME": str(self.live / "home"),
            "XDG_CONFIG_HOME": str(self.live / "config"),
            "XDG_DATA_HOME": str(self.live / "data"),
            "XDG_CACHE_HOME": str(self.live / "cache"),
            "XDG_STATE_HOME": str(self.live / "state"),
            "XDG_RUNTIME_DIR": str(self.live / "run"),
            "DISPLAY": ":97",
            "WAYLAND_DISPLAY": "live-wayland",
            "DBUS_SESSION_BUS_ADDRESS": "unix:path=/tmp/live-session-bus",
            "DBUS_STARTER_ADDRESS": "unix:path=/tmp/live-starter-bus",
            "DBUS_STARTER_BUS_TYPE": "session",
            "QML_IMPORT_PATH": "/live/qml",
            "QML2_IMPORT_PATH": "/live/qml2",
            "TMPDIR": str(self.tmp),
            "GC_TEST_DBUS_LOG": str(self.env_log),
            "GC_TEST_HOST_PROBE_LOG": str(self.host_probe_log),
            "GC_TEST_DBUS_MODE": "exit",
            "GC_TEST_DBUS_PIDFILE": str(self.pidfile),
            "GC_TEST_DBUS_READY": str(self.ready),
        })

    def bus_env(self) -> dict[str, str]:
        data = {}
        for line in self.env_log.read_text(encoding="utf-8").splitlines():
            key, value = line.split("=", 1)
            data[key] = value
        return data

    def assert_isolated_host_probes(self, expected_names=("kwin_wayland", "plasmashell")):
        lines = self.host_probe_log.read_text(encoding="utf-8").splitlines()
        entries = {}
        for line in lines:
            parts = line.split()
            fields = dict(part.split("=", 1) for part in parts[1:])
            entries[parts[0]] = fields
        for name in expected_names:
            self.assertIn(name, entries)
            fields = entries[name]
            self.assertEqual(fields.get("QT_QPA_PLATFORM"), "offscreen")
            self.assertNotEqual(fields.get("HOME"), str(self.live / "home"))
            self.assertFalse(fields.get("HOME", "").startswith(str(self.live) + os.sep))
            self.assertNotEqual(fields.get("XDG_RUNTIME_DIR"), str(self.live / "run"))
            self.assertFalse(
                fields.get("XDG_RUNTIME_DIR", "").startswith(str(self.live) + os.sep)
            )

    def assert_private_bus_env(self, services=(), plasma_link=False):
        env = self.bus_env()
        live_values = {
            "HOME": str(self.live / "home"),
            "XDG_CONFIG_HOME": str(self.live / "config"),
            "XDG_DATA_HOME": str(self.live / "data"),
            "XDG_CACHE_HOME": str(self.live / "cache"),
            "XDG_STATE_HOME": str(self.live / "state"),
            "XDG_RUNTIME_DIR": str(self.live / "run"),
        }
        for name, live_value in live_values.items():
            value = env.get(name, "")
            self.assertTrue(value, f"{name} missing from bus environment")
            self.assertNotEqual(value, live_value)
            self.assertFalse(str(Path(value)).startswith(str(self.live) + os.sep), (name, value))
            self.assertEqual(env.get(f"DIR_{name}"), "700", (name, env))
        self.assertEqual(env.get("DISPLAY"), "__UNSET__")
        self.assertNotEqual(env.get("WAYLAND_DISPLAY"), "live-wayland")
        self.assertNotEqual(env.get("DBUS_SESSION_BUS_ADDRESS", ""), "unix:path=/tmp/live-session-bus")
        self.assertEqual(env.get("DBUS_STARTER_ADDRESS"), "__UNSET__")
        self.assertEqual(env.get("DBUS_STARTER_BUS_TYPE"), "__UNSET__")
        self.assertEqual(env.get("QML_IMPORT_PATH"), "__UNSET__")
        self.assertEqual(env.get("QML2_IMPORT_PATH"), "__UNSET__")
        found = set(filter(None, env.get("SERVICES", "").split(",")))
        for service in services:
            self.assertIn(service, found)
        if plasma_link:
            self.assertEqual(env.get("PLASMA_LINK"), "yes")
        return env

    def assert_private_root_removed(self, home_value: str, levels: int = 1):
        path = Path(home_value)
        for _ in range(levels):
            path = path.parent
        self.assertFalse(path.exists(), f"private root was not removed: {path}")
        return path

    def wait_dead(self, pid: int, timeout: float = 5.0) -> None:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if not process_alive(pid):
                return
            time.sleep(0.05)
        self.fail(f"process {pid} survived teardown")

    def run_script(self, script: str, args, *, timeout: float = 20.0,
                   env_overrides=None):
        env = dict(self.env)
        if env_overrides:
            env.update(env_overrides)
        if self.env_log.exists():
            self.env_log.unlink()
        if self.host_probe_log.exists():
            self.host_probe_log.unlink()
        return subprocess.run(
            ["bash", str(RUNTIME / script), *args],
            capture_output=True, text=True, timeout=timeout, env=env,
        )

    def test_nested_plasma_check_inner_gets_private_environment(self) -> None:
        source = self.tmp / "source"
        (source / "runtime" / "evidence").mkdir(parents=True)
        result = self.run_script(
            "nested-plasma-check.sh", ["--no-build"],
            env_overrides={
                "GC_TEST_DBUS_MODE": "exec",
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
            },
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("RESULT: FAIL", result.stdout)
        env = self.assert_private_bus_env(
            services=("org.nachotek.GalacticChaos.WorldService.service",),
        )
        self.assert_private_root_removed(env["HOME"])
        summaries = list((source / "runtime" / "evidence").glob("*/summary.txt"))
        self.assertEqual(len(summaries), 1, result.stdout + result.stderr)
        summary = summaries[0].read_text(encoding="utf-8")
        self.assertIn("staged galactic-chaos-worldservice missing", summary)
        self.assertEqual(summary.splitlines()[-1], "RESULT: FAIL 2/3")
        self.assertEqual(result.stdout.splitlines()[-1], "RESULT: FAIL 2/3")

    def test_dense_plasma_bus_gets_private_environment_and_teardown_proof(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        result = self.run_script(
            "measure-dense-plasma.sh",
            [str(build), str(evidence), "survey", "1", "--visual-parity"],
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        env = self.assert_private_bus_env(
            services=("org.kde.ActivityManager.service",),
            plasma_link=True,
        )
        self.assert_isolated_host_probes()
        self.assertIn("plasmashell 6.8.4", (evidence / "host.txt").read_text())
        root = self.assert_private_root_removed(env["HOME"], levels=2)
        self.assertIn("PASS teardown", (evidence / "teardown.txt").read_text())
        self.assertIn("PASS teardown", (evidence / "parity" / "teardown.txt").read_text())

    def test_dense_plasma_reaps_activated_process_group(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        result = self.run_script(
            "measure-dense-plasma.sh",
            [str(build), str(evidence), "survey", "1", "--visual-parity"],
            env_overrides={"GC_TEST_DBUS_MODE": "orphan"},
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        child = int(self.pidfile.read_text().strip())
        self.wait_dead(child)
        self.assertFalse(Path(self.bus_env()["HOME"]).parent.parent.exists())

    def test_dense_plasma_reaps_escaped_activated_helper(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        result = self.run_script(
            "measure-dense-plasma.sh",
            [str(build), str(evidence), "survey", "1", "--visual-parity"],
            env_overrides={
                "GC_TEST_DBUS_MODE": "orphan",
                "GC_TEST_DBUS_ESCAPE": "1",
            },
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        child = int(self.pidfile.read_text().strip())
        self.wait_dead(child)
        env = self.bus_env()
        self.assertFalse(Path(env["HOME"]).parent.parent.exists())
        self.assertIn("PASS teardown", (evidence / "teardown.txt").read_text())

    def test_dense_plasma_signal_trap_cleans_private_group_and_root(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        env = dict(self.env)
        env["GC_TEST_DBUS_MODE"] = "spawn"
        proc = subprocess.Popen(
            ["bash", str(RUNTIME / "measure-dense-plasma.sh"),
             str(build), str(evidence), "survey", "1", "--visual-parity"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
        )
        self.addCleanup(lambda: proc.poll() is None and proc.kill())
        deadline = time.monotonic() + 10
        while not self.ready.exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertTrue(self.ready.exists(), "fake bus did not start")
        child = int(self.pidfile.read_text().strip())
        proc.send_signal(signal.SIGTERM)
        proc.communicate(timeout=10)
        self.assertNotEqual(proc.returncode, 0)
        self.wait_dead(child)
        recorded = self.bus_env()
        self.assertFalse(Path(recorded["HOME"]).parent.parent.exists())
        self.assertTrue((evidence / "teardown.txt").exists())
        self.assertIn("PASS teardown", (evidence / "teardown.txt").read_text())

    def test_installed_smoke_bus_gets_private_environment_and_teardown_proof(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        result = self.run_script(
            "installed-plasma-smoke.sh", [str(build), str(evidence)],
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        env = self.assert_private_bus_env(
            services=(
                "org.nachotek.GalacticChaos.WorldService.service",
                "org.kde.ActivityManager.service",
            ),
            plasma_link=True,
        )
        self.assert_private_root_removed(env["HOME"])
        self.assertIn("PASS teardown", (evidence / "teardown.txt").read_text())

    def test_installed_smoke_reaps_activated_process_group(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        result = self.run_script(
            "installed-plasma-smoke.sh", [str(build), str(evidence)],
            env_overrides={"GC_TEST_DBUS_MODE": "orphan"},
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        child = int(self.pidfile.read_text().strip())
        self.wait_dead(child)
        self.assertFalse(Path(self.bus_env()["HOME"]).parent.exists())

    def test_installed_smoke_reaps_escaped_activated_helper(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        result = self.run_script(
            "installed-plasma-smoke.sh", [str(build), str(evidence)],
            env_overrides={
                "GC_TEST_DBUS_MODE": "orphan",
                "GC_TEST_DBUS_ESCAPE": "1",
            },
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        child = int(self.pidfile.read_text().strip())
        self.wait_dead(child)
        self.assertFalse(Path(self.bus_env()["HOME"]).parent.exists())

    def test_installed_smoke_signal_trap_cleans_private_group_and_root(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        env = dict(self.env)
        env["GC_TEST_DBUS_MODE"] = "spawn"
        proc = subprocess.Popen(
            ["bash", str(RUNTIME / "installed-plasma-smoke.sh"),
             str(build), str(evidence)],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
        )
        self.addCleanup(lambda: proc.poll() is None and proc.kill())
        deadline = time.monotonic() + 10
        while not self.ready.exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertTrue(self.ready.exists(), "fake bus did not start")
        child = int(self.pidfile.read_text().strip())
        proc.send_signal(signal.SIGTERM)
        proc.communicate(timeout=10)
        self.assertNotEqual(proc.returncode, 0)
        self.wait_dead(child)
        recorded = self.bus_env()
        self.assertFalse(Path(recorded["HOME"]).parent.exists())
        self.assertTrue((evidence / "teardown.txt").exists())
        self.assertIn("PASS teardown", (evidence / "teardown.txt").read_text())

    def test_paced_frames_bus_gets_private_environment_before_reexec(self) -> None:
        result = self.run_script(
            "measure-paced-frames.sh",
            ["--no-build", "--only", "1x1280x800", "--warmup", "0", "--duration", "1"],
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        env = self.assert_private_bus_env()
        self.assert_private_root_removed(env["HOME"])

    def test_paced_frames_help_preserves_cli_and_cleans_root(self) -> None:
        result = self.run_script(
            "measure-paced-frames.sh", ["--help"],
            env_overrides={"GC_TEST_DBUS_MODE": "exec"},
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Usage", result.stdout)
        env = self.assert_private_bus_env()
        self.assert_private_root_removed(env["HOME"])

    def test_paced_frames_reaps_activated_process_group_and_escapee(self) -> None:
        for escape in ("0", "1"):
            with self.subTest(escape=escape):
                args = [
                    "--no-build", "--only", "1x1280x800",
                    "--warmup", "0", "--duration", "1",
                ]
                result = self.run_script(
                    "measure-paced-frames.sh", args,
                    env_overrides={
                        "GC_TEST_DBUS_MODE": "orphan",
                        "GC_TEST_DBUS_ESCAPE": escape,
                    },
                )
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                child = int(self.pidfile.read_text().strip())
                self.wait_dead(child)
                env = self.bus_env()
                self.assert_private_root_removed(env["HOME"])

    def test_paced_frames_signal_trap_reaps_private_group(self) -> None:
        env = dict(self.env)
        env["GC_TEST_DBUS_MODE"] = "spawn"
        proc = subprocess.Popen(
            ["bash", str(RUNTIME / "measure-paced-frames.sh"),
             "--no-build", "--only", "1x1280x800"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
        )
        self.addCleanup(lambda: proc.poll() is None and proc.kill())
        deadline = time.monotonic() + 10
        while not self.ready.exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertTrue(self.ready.exists(), "fake bus did not start")
        child = int(self.pidfile.read_text().strip())
        proc.send_signal(signal.SIGTERM)
        proc.communicate(timeout=10)
        self.assertNotEqual(proc.returncode, 0)
        self.wait_dead(child)
        env_log = self.bus_env()
        self.assert_private_root_removed(env_log["HOME"])

    def test_plasma_pace_host_probes_are_offscreen_and_isolated(self) -> None:
        repo = self.tmp / "repo"
        runtime = repo / "runtime"
        runtime.mkdir(parents=True)
        (runtime / "evidence").mkdir()
        for name in ("measure-plasma-pace.sh", "private-session.sh"):
            shutil.copy2(RUNTIME / name, runtime / name)
        copied = runtime / "measure-plasma-pace.sh"
        copied.write_text(
            copied.read_text(encoding="utf-8").replace(
                'export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH"',
                'export PATH="$PATH"',
            ),
            encoding="utf-8",
        )
        stage_bin = runtime / "stage" / "bin"
        stage_bin.mkdir(parents=True)
        write_executable(
            stage_bin / "galactic-chaos-worldservice", "#!/bin/sh\nexit 0\n"
        )
        evidence = runtime / "evidence" / "case"
        result = subprocess.run(
            [
                "bash", str(runtime / "measure-plasma-pace.sh"),
                "--no-build", "--cases", "dense-1", "--evidence", str(evidence),
            ],
            capture_output=True, text=True, timeout=20, env=self.env,
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        host = (evidence / "host.txt").read_text(encoding="utf-8")
        self.assertIn("kwin=kwin_wayland 6.8.4", host)
        self.assertIn("plasmashell=plasmashell 6.8.4", host)
        self.assert_isolated_host_probes()

    def test_nested_plasma_check_outer_cleans_root_without_inner(self) -> None:
        result = self.run_script(
            "nested-plasma-check.sh", [],
            env_overrides={"GC_TEST_DBUS_COMPLETE_VERDICT": "1"},
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        env = self.assert_private_bus_env(
            services=("org.nachotek.GalacticChaos.WorldService.service",),
        )
        self.assert_private_root_removed(env["HOME"])

    def test_prepare_private_dirs_requires_success_and_rejects_empty_paths(self) -> None:
        private = RUNTIME / "private-session.sh"
        with tempfile.TemporaryDirectory(dir=self.tmp) as tmp:
            base = Path(tmp)
            blocker = base / "not-a-dir"
            blocker.write_text("file", encoding="utf-8")
            valid = base / "valid"
            commands = [
                ('source "$1"; gc_prepare_private_dirs "" "$2"',
                 [str(private), str(valid)]),
                ('source "$1"; gc_prepare_private_dirs "$2" "$3"',
                 [str(private), str(blocker / "child"), str(valid)]),
            ]
            for body, args in commands:
                result = subprocess.run(
                    ["bash", "-c", body, "bash", *args],
                    capture_output=True, text=True, timeout=10,
                )
                self.assertNotEqual(
                    result.returncode, 0, result.stdout + result.stderr,
                )
                self.assertFalse(
                    valid.exists(),
                    f"directory prep continued after failure: {result.stderr}",
                )

    def test_reap_private_processes_rejects_invalid_runtime_dir(self) -> None:
        private = RUNTIME / "private-session.sh"
        result = subprocess.run(
            [
                "bash", "-c",
                'source "$1"; gc_reap_private_processes "relative" 0',
                "bash", str(private),
            ],
            capture_output=True, text=True, timeout=10,
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_remove_private_root_requires_scanner_success(self) -> None:
        private = RUNTIME / "private-session.sh"
        for scanner_rc in (1, 2):
            with self.subTest(scanner_rc=scanner_rc):
                with tempfile.TemporaryDirectory(dir=self.tmp) as tmp:
                    base = Path(tmp)
                    stub = base / "bin"
                    stub.mkdir()
                    write_executable(
                        stub / "python3",
                        f"#!/usr/bin/env bash\nexit {scanner_rc}\n",
                    )
                    root = base / "private"
                    (root / "run").mkdir(parents=True)
                    report = base / "report" / "teardown.txt"
                    env = os.environ.copy()
                    env["PATH"] = f"{stub}:{env.get('PATH', '')}"
                    result = subprocess.run(
                        [
                            "bash", "-c",
                            'source "$1"; gc_remove_private_root "$2" "$3" "$4" 0',
                            "bash", str(private), str(root / "run"), str(root),
                            str(report),
                        ],
                        capture_output=True, text=True, timeout=10, env=env,
                    )
                    self.assertNotEqual(
                        result.returncode, 0, result.stdout + result.stderr,
                    )
                    self.assertTrue(root.exists(), "root removed after scanner error")
                    text = report.read_text(encoding="utf-8")
                    self.assertIn("FAIL teardown", text)
                    self.assertIn("scanner", text)
                    self.assertIn("private root preserved", text)
                    self.assertIn("RESULT: FAIL", text)

    def _guard_script_paths(self, name: str) -> tuple[Path, Path]:
        guard = self.tmp / f"{name}-guard"
        guard.mkdir()
        log = self.tmp / f"{name}-guard.log"
        body = (
            "#!/usr/bin/env bash\n"
            f'printf \'%s %s\\n\' "${{0##*/}}" "$*" >> "{log}"\n'
            "exit 1\n"
        )
        for command in ("mkdir", "chmod"):
            write_executable(guard / command, body)
        write_executable(
            guard / "python3",
            "#!/usr/bin/env bash\n"
            f'printf \'%s %s\\n\' "python3" "$*" >> "{log}"\n'
            "exit 0\n",
        )
        return guard, log

    def test_mktemp_failure_aborts_before_targeting_system_directories(self) -> None:
        for script, args in (
            ("nested-plasma-check.sh", []),
            ("measure-paced-frames.sh", ["--no-build"]),
        ):
            with self.subTest(script=script):
                guard, log = self._guard_script_paths(script.replace(".sh", ""))
                write_executable(
                    guard / "mktemp", "#!/usr/bin/env bash\nexit 1\n",
                )
                result = self.run_script(
                    script, args,
                    env_overrides={
                        "PATH": f"{guard}:{self.env['PATH']}",
                    },
                )
                self.assertNotEqual(
                    result.returncode, 0, result.stdout + result.stderr,
                )
                self.assertFalse(
                    log.exists(),
                    f"{script} touched paths after mktemp failure:\n"
                    f"{log.read_text(encoding='utf-8') if log.exists() else ''}",
                )

    def test_directory_prep_failure_aborts_and_cleans_private_root(self) -> None:
        for script, args in (
            ("nested-plasma-check.sh", []),
            ("measure-paced-frames.sh", ["--no-build"]),
        ):
            with self.subTest(script=script):
                guard = self.tmp / f"prep-{script.replace('.sh', '')}-guard"
                guard.mkdir()
                write_executable(
                    guard / "chmod", "#!/usr/bin/env bash\nexit 1\n",
                )
                work_tmp = self.tmp / f"prep-{script.replace('.sh', '')}-tmp"
                work_tmp.mkdir()
                result = self.run_script(
                    script, args,
                    env_overrides={
                        "PATH": f"{guard}:{self.env['PATH']}",
                        "TMPDIR": str(work_tmp),
                    },
                )
                self.assertNotEqual(
                    result.returncode, 0, result.stdout + result.stderr,
                )
                self.assertEqual([], list(work_tmp.iterdir()))
                self.assertFalse(self.env_log.exists(), "private bus was started")

    def test_nested_outer_requires_root_deletion_success(self) -> None:
        guard = self.tmp / "nested-rm-guard"
        guard.mkdir()
        write_executable(guard / "rm", "#!/usr/bin/env bash\nexit 1\n")
        result = self.run_script(
            "nested-plasma-check.sh", [],
            env_overrides={
                "PATH": f"{guard}:{self.env['PATH']}",
                "GC_TEST_DBUS_COMPLETE_VERDICT": "1",
            },
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        env = self.bus_env()
        root = Path(env["HOME"]).parent
        self.assertTrue(root.exists(), "private root unexpectedly removed")
        self.assertIn("teardown failed", result.stderr)

    def test_nested_final_teardown_requires_root_deletion_success(self) -> None:
        source = self.tmp / "source-rm"
        (source / "runtime" / "evidence").mkdir(parents=True)
        result = self.run_script(
            "nested-plasma-check.sh", ["--no-build"],
            env_overrides={
                "GC_TEST_DBUS_MODE": "exec",
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
                "BASH_FUNC_rm%%": "() { return 1; }",
            },
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        evidence = None
        for line in result.stdout.splitlines():
            if line.startswith("evidence: "):
                evidence = Path(line.split("evidence: ", 1)[1])
                break
        self.assertIsNotNone(evidence, result.stdout + result.stderr)
        summary = (evidence / "summary.txt").read_text(encoding="utf-8")
        self.assertIn("private root deletion failed", summary)
        self.assertIn("teardown failed; private root preserved", result.stderr)
        self.assertIn("RESULT: FAIL", summary.splitlines()[-1])
        self.assertIn("RESULT: FAIL", result.stdout.splitlines()[-1])
        env = self.bus_env()
        root = Path(env["HOME"]).parent
        self.assertTrue(root.exists(), "private root removed despite rm failure")
        shutil.rmtree(root, ignore_errors=True)

    def test_nested_self_test_verdict_before_private_session(self) -> None:
        source = self.tmp / "selftest-source"
        (source / "runtime" / "evidence").mkdir(parents=True)
        result = self.run_script(
            "nested-plasma-check.sh", ["--self-test"],
            env_overrides={
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
                "GC_TEST_DBUS_MODE": "exec",
            },
        )
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertEqual(result.stdout.splitlines()[-1], "RESULT: FAIL 1/2")
        self.assertFalse(
            self.env_log.exists(), "self-test created/started a private bus session",
        )
        summaries = list((source / "runtime" / "evidence").glob("*/summary.txt"))
        self.assertEqual(len(summaries), 1, result.stdout + result.stderr)
        summary = summaries[0].read_text(encoding="utf-8")
        self.assertEqual(summary.splitlines()[-1], "RESULT: FAIL 1/2")
        self.assertIn("passed: 1  failed: 1  skipped: 0", summary)
        self.assertIn("exit code: 1", summary)
        fail_lines = [
            line for line in summary.splitlines() if line.startswith("FAIL  ")
        ]
        self.assertEqual(
            fail_lines, ["FAIL  self-test: synthetic failing check (deliberate)"],
        )
        self.assertNotIn("private root:", result.stdout)

    def test_nested_final_reaps_private_helper_without_premature_failure(self) -> None:
        source = self.tmp / "helper-source"
        (source / "runtime" / "evidence").mkdir(parents=True)
        result = self.run_script(
            "nested-plasma-check.sh", ["--no-build"],
            env_overrides={
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
                "GC_TEST_DBUS_MODE": "exec",
                "GC_TEST_DBUS_BACKGROUND_HELPER": "1",
            },
        )
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        helper_pidfile = self.pidfile
        self.assertTrue(helper_pidfile.exists(), result.stdout + result.stderr)
        self.wait_dead(int(helper_pidfile.read_text(encoding="utf-8").strip()))
        env = self.assert_private_bus_env(
            services=("org.nachotek.GalacticChaos.WorldService.service",),
        )
        self.assert_private_root_removed(env["HOME"])
        summaries = list((source / "runtime" / "evidence").glob("*/summary.txt"))
        self.assertEqual(len(summaries), 1, result.stdout + result.stderr)
        summary = summaries[0].read_text(encoding="utf-8")
        self.assertIn("staged galactic-chaos-worldservice missing", summary)
        self.assertIn("PASS  teardown: no processes remain in the private session", summary)
        self.assertIn("PASS  teardown: private Wayland socket released", summary)
        fail_lines = [
            line for line in summary.splitlines() if line.startswith("FAIL  ")
        ]
        self.assertEqual(len(fail_lines), 1, summary)
        self.assertEqual(result.stdout.splitlines()[-1], "RESULT: FAIL 2/3")
        self.assertEqual(summary.splitlines()[-1], "RESULT: FAIL 2/3")

    def test_nested_missing_and_partial_verdict_state_fail(self) -> None:
        for label, overrides in (
            ("missing", {}),
            ("partial", {"GC_TEST_DBUS_PARTIAL_VERDICT": "1"}),
            ("empty", {"GC_TEST_DBUS_EMPTY_VERDICT": "1"}),
        ):
            with self.subTest(label=label):
                source = self.tmp / f"state-{label}"
                (source / "runtime" / "evidence").mkdir(parents=True)
                env_overrides = {"GC_VERIFICATION_SOURCE_ROOT": str(source)}
                env_overrides.update(overrides)
                result = self.run_script(
                    "nested-plasma-check.sh", [],
                    env_overrides=env_overrides,
                )
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("RESULT: FAIL", result.stdout.splitlines()[-1])
                env = self.bus_env()
                root = Path(env["HOME"]).parent
                self.assertTrue(root.exists(), "root removed without valid verdict")
                self.addCleanup(shutil.rmtree, root, True)
                self.assertIn("teardown failed; private root preserved", result.stderr)
                summaries = list(
                    (source / "runtime" / "evidence").glob("*/summary.txt")
                )
                self.assertEqual(len(summaries), 1, result.stdout + result.stderr)
                summary = summaries[0].read_text(encoding="utf-8")
                self.assertIn("verdict state missing or incomplete", summary)
                self.assertEqual(
                    summary.splitlines()[-1], result.stdout.splitlines()[-1],
                )

    def test_nested_rejects_summary_write_failure(self) -> None:
        source = self.tmp / "summary-fail"
        evidence = source / "runtime" / "evidence" / "19700101T000000Z"
        (evidence / "summary.txt").mkdir(parents=True)
        stub = self.tmp / "date-bin"
        stub.mkdir()
        write_executable(
            stub / "date",
            "#!/usr/bin/env bash\nprintf '19700101T000000Z\\n'\n",
        )
        result = self.run_script(
            "nested-plasma-check.sh", ["--self-test"],
            env_overrides={
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
                "PATH": f"{stub}:{self.env['PATH']}",
            },
        )
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("could not write summary.txt", result.stdout)
        self.assertEqual(result.stdout.splitlines()[-1], "RESULT: FAIL 1/2")

    def test_nested_final_reaps_nondumpable_bus_session_member(self) -> None:
        source = self.tmp / "nondump-bus-source"
        (source / "runtime" / "evidence").mkdir(parents=True)
        result = self.run_script(
            "nested-plasma-check.sh", [],
            env_overrides={
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
                "GC_TEST_DBUS_MODE": "nondumpable",
                "GC_TEST_DBUS_COMPLETE_VERDICT": "1",
            },
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        child = int(self.pidfile.read_text(encoding="utf-8").strip())
        self.wait_dead(child)
        env = self.assert_private_bus_env(
            services=("org.nachotek.GalacticChaos.WorldService.service",),
        )
        self.assert_private_root_removed(env["HOME"])
        self.assertEqual(result.stdout.splitlines()[-1], "RESULT: PASS 3/3")

    def test_nested_final_reaps_nondumpable_tracked_child_session(self) -> None:
        source = self.tmp / "nondump-tracked-source"
        (source / "runtime" / "evidence").mkdir(parents=True)
        program = self.tmp / "nondump-program.py"
        write_executable(
            program,
            f"#!{sys.executable}\n"
            "import ctypes, os, signal, sys, time\n"
            "libc = ctypes.CDLL(None, use_errno=True)\n"
            "if libc.prctl(4, 0, 0, 0, 0) != 0:\n"
            "    raise SystemExit('PR_SET_DUMPABLE failed')\n"
            "signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
            "with open(sys.argv[1], 'w') as handle:\n"
            "    handle.write(str(os.getpid()))\n"
            "with open(sys.argv[2], 'w') as handle:\n"
            "    handle.write('ready')\n"
            "while True:\n"
            "    time.sleep(1)\n",
        )
        pidfile = self.tmp / "tracked.pid"
        ready = self.tmp / "tracked.ready"
        result = self.run_script(
            "nested-plasma-check.sh", ["--no-build"],
            env_overrides={
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
                "GC_TEST_DBUS_MODE": "exec",
                "GC_TEST_DBUS_TRACKED_SESSION": "1",
                "GC_TEST_TRACKED_PROGRAM": str(program),
                "GC_TEST_TRACKED_PIDFILE": str(pidfile),
                "GC_TEST_TRACKED_READY": str(ready),
            },
        )
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertTrue(ready.exists(), result.stdout + result.stderr)
        child = int(pidfile.read_text(encoding="utf-8").strip())
        self.wait_dead(child)
        env = self.assert_private_bus_env(
            services=("org.nachotek.GalacticChaos.WorldService.service",),
        )
        self.assert_private_root_removed(env["HOME"])
        summaries = list((source / "runtime" / "evidence").glob("*/summary.txt"))
        self.assertEqual(len(summaries), 1, result.stdout + result.stderr)
        summary = summaries[0].read_text(encoding="utf-8")
        self.assertIn("PASS  teardown: no processes remain in the private session", summary)
        fail_lines = [
            line for line in summary.splitlines() if line.startswith("FAIL  ")
        ]
        self.assertEqual(len(fail_lines), 1, summary)
        self.assertEqual(result.stdout.splitlines()[-1], "RESULT: FAIL 2/3")

    def test_nested_final_socket_still_bound_fails_preserves_root(self) -> None:
        source = self.tmp / "socket-source"
        (source / "runtime" / "evidence").mkdir(parents=True)
        holder_pidfile = self.tmp / "nested-holder.pid"
        result = self.run_script(
            "nested-plasma-check.sh", ["--no-build"],
            env_overrides={
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
                "GC_TEST_DBUS_MODE": "exec",
                "GC_TEST_DBUS_BIND_SOCKET": "1",
                "GC_TEST_HOLDER_PIDFILE": str(holder_pidfile),
            },
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue(holder_pidfile.exists(), result.stdout + result.stderr)
        holder = int(holder_pidfile.read_text(encoding="utf-8").strip())

        def stop_holder() -> None:
            if process_alive(holder):
                os.kill(holder, signal.SIGKILL)

        env = self.bus_env()
        root = Path(env["HOME"]).parent
        self.assertTrue(root.exists(), "private root removed while socket bound")
        self.addCleanup(shutil.rmtree, root, True)
        self.addCleanup(stop_holder)
        summaries = list((source / "runtime" / "evidence").glob("*/summary.txt"))
        self.assertEqual(len(summaries), 1, result.stdout + result.stderr)
        summary = summaries[0].read_text(encoding="utf-8")
        self.assertIn("still holds the private Wayland socket", summary)
        self.assertIn("teardown failed; private root preserved", result.stderr)
        self.assertEqual(summary.splitlines()[-1], result.stdout.splitlines()[-1])
        self.assertEqual(result.stdout.splitlines()[-1], "RESULT: FAIL 1/3")

    def test_nested_final_scanner_survivors_fail_preserves_root(self) -> None:
        source = self.tmp / "survivor-source"
        (source / "runtime" / "evidence").mkdir(parents=True)
        stub = self.tmp / "survivor-bin"
        stub.mkdir()
        write_executable(
            stub / "python3",
            "#!/usr/bin/env bash\nprintf '999999\\n'\nexit 1\n",
        )
        result = self.run_script(
            "nested-plasma-check.sh", [],
            env_overrides={
                "GC_VERIFICATION_SOURCE_ROOT": str(source),
                "PATH": f"{stub}:{self.env['PATH']}",
                "GC_TEST_DBUS_COMPLETE_VERDICT": "1",
            },
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        env = self.bus_env()
        root = Path(env["HOME"]).parent
        self.assertTrue(root.exists(), "private root removed after survivor failure")
        self.addCleanup(shutil.rmtree, root, True)
        self.assertIn("teardown failed; private root preserved", result.stderr)
        summaries = list((source / "runtime" / "evidence").glob("*/summary.txt"))
        self.assertEqual(len(summaries), 1, result.stdout + result.stderr)
        summary = summaries[0].read_text(encoding="utf-8")
        self.assertIn("private processes remain: 999999", summary)
        self.assertEqual(summary.splitlines()[-1], result.stdout.splitlines()[-1])
        self.assertEqual(result.stdout.splitlines()[-1], "RESULT: FAIL 1/2")

    def test_nested_and_paced_require_scanner_success_to_remove_root(self) -> None:
        for script, args in (
            ("nested-plasma-check.sh", []),
            ("measure-paced-frames.sh", ["--no-build"]),
        ):
            with self.subTest(script=script):
                stub = self.tmp / f"scanner-{script.replace('.sh', '')}"
                stub.mkdir()
                write_executable(
                    stub / "python3",
                    "#!/usr/bin/env bash\nexit 1\n",
                )
                result = self.run_script(
                    script, args,
                    env_overrides={
                        "PATH": f"{stub}:{self.env['PATH']}",
                        "GC_TEST_DBUS_COMPLETE_VERDICT": "1",
                    },
                )
                self.assertNotEqual(
                    result.returncode, 0, result.stdout + result.stderr,
                )
                env = self.bus_env()
                root = Path(env["HOME"]).parent
                self.assertTrue(
                    root.exists(),
                    f"{script} removed root after scanner error",
                )
                self.assertIn("teardown failed", result.stderr)

    def test_paced_frames_inner_cleanup_defers_private_bus_reaping_to_outer(self) -> None:
        repo = self.tmp / "paced-repo"
        runtime = repo / "runtime"
        (runtime / "fixtures").mkdir(parents=True)
        (runtime / "evidence").mkdir()
        shutil.copy2(
            RUNTIME / "private-session.sh", runtime / "private-session.sh",
        )
        script = runtime / "measure-paced-frames.sh"
        text = (RUNTIME / "measure-paced-frames.sh").read_text(encoding="utf-8")
        text = text.replace(
            'export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH"',
            'export PATH="$PATH"',
        )
        script.write_text(text, encoding="utf-8")
        script.chmod(0o755)
        (runtime / "fixtures" / "scene-69.json").write_text(
            "[" + ",".join(['{"kind":"star"}'] * 69) + "]",
            encoding="utf-8",
        )
        probe_dir = runtime / "measure-build"
        probe_dir.mkdir()
        write_executable(
            probe_dir / "galactic-chaos-frame-probe",
            "#!/usr/bin/env bash\n"
            "printf 'RESULT %s\\n' "
            "'{\"label\":\"probe\",\"scene\":\"survey\",\"outputs\":1,\"objects\":69,"
            "\"p50_ms\":1.0,\"p95_ms\":1.0,\"p99_ms\":1.0,\"max_ms\":1.0,"
            "\"over20ms\":0,\"frames\":10,\"active_quality\":0}'\n",
        )
        bin_dir = self.tmp / "paced-bin"
        bin_dir.mkdir()
        write_executable(
            bin_dir / "kwin_wayland",
            "#!/usr/bin/env bash\n"
            "socket=\n"
            "while (($#)); do\n"
            "  case \"$1\" in --socket) socket=$2; shift 2 ;; *) shift ;; esac\n"
            "done\n"
            "/usr/bin/python3 - \"$XDG_RUNTIME_DIR/$socket\" <<'PY'\n"
            "import socket, sys\n"
            "s = socket.socket(socket.AF_UNIX)\n"
            "s.bind(sys.argv[1])\n"
            "s.listen(1)\n"
            "PY\n"
            "exec /bin/sleep 120\n",
        )
        pidfile = self.tmp / "paced-bus.pid"
        status_file = self.tmp / "paced-bus.status"
        write_executable(
            bin_dir / "dbus-run-session",
            "#!/usr/bin/env bash\n"
            "/bin/sleep 120 &\n"
            "bus_pid=$!\n"
            "printf '%s\\n' \"$bus_pid\" > \"$GC_PACED_BUS_PID\"\n"
            "while (($#)); do\n"
            "  if [[ $1 == -- ]]; then shift; break; fi\n"
            "  shift\n"
            "done\n"
            "\"$@\"\n"
            "status=$?\n"
            "if kill -0 \"$bus_pid\" 2>/dev/null; then\n"
            "  printf 'alive\\n' > \"$GC_PACED_BUS_STATUS\"\n"
            "else\n"
            "  printf 'dead\\n' > \"$GC_PACED_BUS_STATUS\"\n"
            "fi\n"
            "exit \"$status\"\n",
        )
        env = dict(self.env)
        env.update({
            "PATH": f"{bin_dir}:{self.env['PATH']}",
            "GC_PACED_BUS_PID": str(pidfile),
            "GC_PACED_BUS_STATUS": str(status_file),
        })
        result = subprocess.run(
            [
                "bash", str(script), "--no-build", "--only", "1x1280x800",
                "--warmup", "0", "--duration", "1",
            ],
            capture_output=True, text=True, timeout=30, env=env,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(
            status_file.read_text(encoding="utf-8").strip(), "alive",
            result.stdout + result.stderr,
        )
        bus_pid = int(pidfile.read_text(encoding="utf-8").strip())
        self.wait_dead(bus_pid)
        root_lines = [
            line for line in result.stdout.splitlines()
            if line.startswith("private root: ")
        ]
        self.assertTrue(root_lines, result.stdout + result.stderr)
        root = Path(root_lines[0].split(": ", 1)[1])
        self.assertFalse(root.exists(), f"private root not removed: {root}")

    def test_dense_plasma_requires_scanner_success_to_remove_root(self) -> None:
        build = self.tmp / "build"
        build.mkdir()
        evidence = self.tmp / "evidence"
        stub = self.tmp / "scanner-dense"
        stub.mkdir()
        write_executable(
            stub / "python3",
            "#!/usr/bin/env bash\nexit 1\n",
        )
        result = self.run_script(
            "measure-dense-plasma.sh",
            [str(build), str(evidence), "survey", "1", "--visual-parity"],
            env_overrides={"PATH": f"{stub}:{self.env['PATH']}"},
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        env = self.bus_env()
        root = Path(env["HOME"]).parent.parent
        self.assertTrue(root.exists(), "dense root removed after scanner error")
        run_teardown = (evidence / "parity" / "teardown.txt").read_text(
            encoding="utf-8",
        )
        self.assertIn("FAIL teardown", run_teardown)
        self.assertIn("scanner", run_teardown)
        self.assertIn("RESULT: FAIL", run_teardown)
        final_teardown = (evidence / "teardown.txt").read_text(encoding="utf-8")
        self.assertIn("FAIL teardown", final_teardown)
        self.assertIn("RESULT: FAIL", final_teardown)


    def _nested_helper_source(self, *names: str) -> Path:
        text = (RUNTIME / "nested-plasma-check.sh").read_text(encoding="utf-8")
        parts = []
        for name in names:
            start = text.index(f"{name}() {{")
            end = text.index("\n}\n", start) + 3
            parts.append(text[start:end])
        helper = self.tmp / ("nested-" + "-".join(names) + ".sh")
        helper.write_text("\n".join(parts), encoding="utf-8")
        return helper

    def test_nested_reaper_reaps_nondumpable_member_of_verified_session(self) -> None:
        helper = self._nested_helper_source("session_id_of", "reap_private_runtime")
        runtime_dir = self.tmp / "nested-nondump-runtime"
        runtime_dir.mkdir()
        child_pidfile = self.tmp / "nested-nondump.pid"
        ready = self.tmp / "nested-nondump.ready"
        child_code = (
            "import ctypes, os, signal, time\n"
            "libc = ctypes.CDLL(None, use_errno=True)\n"
            "if libc.prctl(4, 0, 0, 0, 0) != 0:\n"
            "    raise OSError(ctypes.get_errno(), 'PR_SET_DUMPABLE')\n"
            "signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
            "with open(os.environ['GC_TEST_READY'], 'w') as handle:\n"
            "    handle.write(str(os.getpid()))\n"
            "while True:\n"
            "    time.sleep(1)\n"
        )
        leader_code = (
            "import os, subprocess, sys\n"
            "child = subprocess.Popen([sys.executable, '-c', "
            "os.environ['GC_TEST_CHILD_CODE']])\n"
            "with open(os.environ['GC_TEST_PIDFILE'], 'w') as handle:\n"
            "    handle.write(str(child.pid))\n"
        )
        env = dict(self.env)
        env.update({
            "XDG_RUNTIME_DIR": str(runtime_dir),
            "GC_TEST_CHILD_CODE": child_code,
            "GC_TEST_PIDFILE": str(child_pidfile),
            "GC_TEST_READY": str(ready),
        })
        leader = subprocess.Popen(
            [sys.executable, "-c", leader_code],
            env=env, preexec_fn=os.setsid,
        )
        session_id = leader.pid
        leader_fields = Path(f"/proc/{session_id}/stat").read_text(
            encoding="utf-8",
        ).rsplit(")", 1)[1].split()
        session_token = f"{session_id}:{leader_fields[19]}"
        self.assertEqual(leader.wait(timeout=5), 0)
        deadline = time.monotonic() + 5
        while not ready.exists() and time.monotonic() < deadline:
            time.sleep(0.02)
        self.assertTrue(ready.exists(), "nondumpable child did not start")
        child_pid = int(child_pidfile.read_text(encoding="utf-8"))

        def stop_child() -> None:
            if process_alive(child_pid):
                os.kill(child_pid, signal.SIGKILL)
        self.addCleanup(stop_child)
        self.assertEqual(os.getsid(child_pid), session_id)
        with self.assertRaises(PermissionError):
            Path(f"/proc/{child_pid}/environ").read_bytes()

        live_env = dict(os.environ)
        live_env.pop("XDG_RUNTIME_DIR", None)
        live = subprocess.Popen(["sleep", "30"], env=live_env)

        def stop_live() -> None:
            if live.poll() is None:
                live.kill()
            live.wait(timeout=5)
        self.addCleanup(stop_live)
        result = subprocess.run(
            [
                "bash", "-c",
                'source "$1"; reap_private_runtime "$2" 2 "" "$3"',
                "bash", str(helper), str(runtime_dir), str(session_token),
            ],
            capture_output=True, text=True, timeout=10, env=self.env,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.wait_dead(child_pid)
        self.assertIsNone(
            live.poll(), "process in an unrelated session was signalled",
        )

    def test_nested_reaper_rejects_unverified_live_session_without_signal(self) -> None:
        helper = self._nested_helper_source("reap_private_runtime")
        runtime_dir = self.tmp / "nested-unverified-runtime"
        runtime_dir.mkdir()
        unrelated_env = dict(os.environ)
        unrelated_env.pop("XDG_RUNTIME_DIR", None)
        live = subprocess.Popen(
            ["sleep", "30"], env=unrelated_env, preexec_fn=os.setsid,
        )

        def stop_live() -> None:
            if live.poll() is None:
                live.kill()
            live.wait(timeout=5)
        self.addCleanup(stop_live)
        fields = Path(f"/proc/{live.pid}/stat").read_text(
            encoding="utf-8",
        ).rsplit(")", 1)[1].split()
        starttime = fields[19]
        for token in (
            str(live.pid),
            f"{live.pid}:{int(starttime) + 1}",
            f"{live.pid}:{starttime}",
        ):
            with self.subTest(token=token):
                result = subprocess.run(
                    [
                        "bash", "-c",
                        'source "$1"; reap_private_runtime "$2" 1 "" "$3"',
                        "bash", str(helper), str(runtime_dir), token,
                    ],
                    capture_output=True, text=True, timeout=10, env=self.env,
                )
                self.assertEqual(
                    result.returncode, 2, result.stdout + result.stderr,
                )
                self.assertIsNone(
                    live.poll(), f"unverified session token signalled: {token}",
                )

    def test_nested_stop_private_pid_uses_pidfd_and_rejects_unverified(self) -> None:
        helper = self._nested_helper_source("stop_private_pid")
        runtime_dir = self.tmp / "stop-pid-runtime"
        runtime_dir.mkdir()
        private_env = dict(os.environ)
        private_env["XDG_RUNTIME_DIR"] = str(runtime_dir)
        child = subprocess.Popen(
            ["bash", "-c", "trap '' TERM; while true; do sleep 1; done"],
            env=private_env,
        )

        def stop_child() -> None:
            if child.poll() is None:
                child.kill()
            child.wait(timeout=5)
        self.addCleanup(stop_child)
        run_env = dict(self.env)
        run_env["XDG_RUNTIME_DIR"] = str(runtime_dir)
        stopped = subprocess.run(
            [
                "bash", "-c",
                'source "$1"; stop_private_pid "$2" 1',
                "bash", str(helper), str(child.pid),
            ],
            capture_output=True, text=True, timeout=10, env=run_env,
        )
        self.assertEqual(stopped.returncode, 0, stopped.stdout + stopped.stderr)
        self.wait_dead(child.pid)

        unrelated_env = dict(os.environ)
        unrelated_env.pop("XDG_RUNTIME_DIR", None)
        unrelated = subprocess.Popen(["sleep", "30"], env=unrelated_env)

        def stop_unrelated() -> None:
            if unrelated.poll() is None:
                unrelated.kill()
            unrelated.wait(timeout=5)
        self.addCleanup(stop_unrelated)
        refused = subprocess.run(
            [
                "bash", "-c",
                'source "$1"; stop_private_pid "$2" 1',
                "bash", str(helper), str(unrelated.pid),
            ],
            capture_output=True, text=True, timeout=10, env=run_env,
        )
        self.assertEqual(refused.returncode, 2, refused.stdout + refused.stderr)
        self.assertIsNone(unrelated.poll(), "unverified pid was signalled")

    def test_nested_stop_group_shuts_down_verified_session(self) -> None:
        helper = self._nested_helper_source("reap_private_runtime", "stop_group")
        runtime_dir = self.tmp / "stop-group-runtime"
        runtime_dir.mkdir()
        token_file = self.tmp / "stop-group.token"
        ready = self.tmp / "stop-group.ready"
        wrapper = (
            "line=$(< \"/proc/$$/stat\") || exit 1\n"
            "rest=${line##*) }\n"
            "read -r -a fields <<< \"$rest\"\n"
            "printf '%s:%s\\n' \"$$\" \"${fields[19]}\" > \"$1\" || exit 1\n"
            "trap '' TERM\n"
            "printf ready > \"$2\"\n"
            "while true; do sleep 1; done\n"
        )
        env = dict(self.env)
        env["XDG_RUNTIME_DIR"] = str(runtime_dir)
        proc = subprocess.Popen(
            ["bash", "-c", wrapper, "bash", str(token_file), str(ready)],
            env=env, preexec_fn=os.setsid,
        )

        def stop_proc() -> None:
            if process_alive(proc.pid):
                os.kill(proc.pid, signal.SIGKILL)
            proc.wait(timeout=5)
        self.addCleanup(stop_proc)
        deadline = time.monotonic() + 5
        while not ready.exists() and time.monotonic() < deadline:
            time.sleep(0.02)
        self.assertTrue(ready.exists(), "group process did not start")
        token = token_file.read_text(encoding="utf-8").strip()
        self.assertEqual(os.getsid(proc.pid), proc.pid)
        command = (
            'source "$1"; NEST="$2"; declare -A GROUP_SESSION=(); '
            'GROUP_SESSION[$3]="$4"; stop_group "$3"'
        )
        result = subprocess.run(
            [
                "bash", "-c", command, "bash", str(helper),
                str(self.tmp / "private-root"), str(proc.pid), token,
            ],
            capture_output=True, text=True, timeout=10, env=env,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.wait_dead(proc.pid)

    def test_nested_stop_plasmashell_propagates_failure_and_keeps_pid(self) -> None:
        helper = self._nested_helper_source("stop_plasmashell")
        script = (
            'source "$1"; PLASMA_PID=4242; '
            'stop_group(){ return 1; }; '
            'if stop_plasmashell; then rc=0; else rc=$?; fi; '
            'printf "fail_rc=%s fail_pid=%s\\n" "$rc" "$PLASMA_PID"; '
            'stop_group(){ return 0; }; '
            'if stop_plasmashell; then rc=0; else rc=$?; fi; '
            'printf "ok_rc=%s ok_pid=%s\\n" "$rc" "${PLASMA_PID:-}"'
        )
        result = subprocess.run(
            ["bash", "-c", script, "bash", str(helper)],
            capture_output=True, text=True, timeout=10, env=self.env,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("fail_rc=1 fail_pid=4242", result.stdout)
        self.assertIn("ok_rc=0 ok_pid=", result.stdout)

    def test_nested_start_plasmashell_requires_previous_owner_disappearance(self) -> None:
        helper = self._nested_helper_source(
            "bus_has_owner_checked", "bus_name_owner", "start_plasmashell",
        )
        scenarios = {
            "stale_same_owner": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell) printf '(true,)\\n' ;;
  GetNameOwner:org.kde.plasmashell) printf "(':1.5',)\\n" ;;
  *) return 1 ;;
esac""",
                "1|4242",
            ),
            "old_owner_still_alive": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell) printf '(true,)\\n' ;;
  GetNameOwner:org.kde.plasmashell)
    if [ ! -e "$marker" ]; then : > "$marker"; printf "(':1.5',)\\n";
    else printf "(':1.7',)\\n"; fi ;;
  NameHasOwner::1.5) printf '(true,)\\n' ;;
  *) return 1 ;;
esac""",
                "1|4242",
            ),
            "clean_replacement": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell) printf '(true,)\\n' ;;
  GetNameOwner:org.kde.plasmashell)
    if [ ! -e "$marker" ]; then : > "$marker"; printf "(':1.5',)\\n";
    else printf "(':1.7',)\\n"; fi ;;
  NameHasOwner::1.5) printf '(false,)\\n' ;;
  *) return 1 ;;
esac""",
                "0|4242",
            ),
            "no_previous_owner": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell)
    if [ ! -e "$marker" ]; then : > "$marker"; printf '(false,)\\n';
    else printf '(true,)\\n'; fi ;;
  GetNameOwner:org.kde.plasmashell) printf "(':1.7',)\\n" ;;
  *) return 1 ;;
esac""",
                "0|4242",
            ),
            "initial_check_transport_error": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell) return 1 ;;
  *) return 1 ;;
esac""",
                "1|",
            ),
            "initial_check_parse_error": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell) printf '(maybe,)\\n' ;;
  *) return 1 ;;
esac""",
                "1|",
            ),
            "initial_owner_query_transport_error": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell) printf '(true,)\\n' ;;
  GetNameOwner:org.kde.plasmashell) return 1 ;;
  *) return 1 ;;
esac""",
                "1|",
            ),
            "previous_disappearance_transport_error": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell) printf '(true,)\\n' ;;
  GetNameOwner:org.kde.plasmashell)
    if [ ! -e "$marker" ]; then : > "$marker"; printf "(':1.5',)\\n";
    else printf "(':1.7',)\\n"; fi ;;
  NameHasOwner::1.5) return 1 ;;
  *) return 1 ;;
esac""",
                "1|4242",
            ),
            "previous_disappearance_parse_error": (
                """case "$method:$name" in
  NameHasOwner:org.kde.plasmashell) printf '(true,)\\n' ;;
  GetNameOwner:org.kde.plasmashell)
    if [ ! -e "$marker" ]; then : > "$marker"; printf "(':1.5',)\\n";
    else printf "(':1.7',)\\n"; fi ;;
  NameHasOwner::1.5) printf '(garbage,)\\n' ;;
  *) return 1 ;;
esac""",
                "1|4242",
            ),
        }
        for label, (gdbus_body, expected) in scenarios.items():
            with self.subTest(label=label):
                marker = self.tmp / f"owner-marker-{label}"
                if marker.exists():
                    marker.unlink()
                script = (
                    'marker="$2"\n'
                    'source "$1"\n'
                    'start_group(){ LAST_PID=4242; }\n'
                    'sleep(){ :; }\n'
                    'gdbus() {\n'
                    '  local method="" name="" arg\n'
                    '  shift\n'
                    '  while (($#)); do\n'
                    '    case "$1" in\n'
                    '      --session) shift ;;\n'
                    '      --dest|--object-path) shift 2 ;;\n'
                    '      --method) method=$2; shift 2 ;;\n'
                    '      *) name=$1; shift ;;\n'
                    '    esac\n'
                    '  done\n'
                    '  method=${method##*.}\n'
                    + gdbus_body
                    + '\n}\n'
                    'if start_plasmashell test; then rc=0; else rc=$?; fi\n'
                    'printf "%s|%s\\n" "$rc" "${PLASMA_PID:-}"\n'
                )
                result = subprocess.run(
                    ["bash", "-c", script, "bash", str(helper), str(marker)],
                    capture_output=True, text=True, timeout=10, env=self.env,
                )
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(
                    result.stdout.strip(), expected,
                    result.stdout + result.stderr,
                )

    def test_nested_socket_helper_detects_bound_and_released(self) -> None:
        helper = self._nested_helper_source("wait_private_socket_unbound")
        with tempfile.TemporaryDirectory(dir=self.tmp) as tmp:
            base = Path(tmp)
            socket_path = base / "gc-nested-socket"
            pidfile = base / "holder.pid"
            holder_code = (
                "import os, socket, sys, time\n"
                "server = socket.socket(socket.AF_UNIX)\n"
                "server.bind(sys.argv[1])\n"
                "server.listen(1)\n"
                "with open(sys.argv[2], 'w') as handle:\n"
                "    handle.write(str(os.getpid()))\n"
                "while True:\n"
                "    time.sleep(1)\n"
            )
            holder_env = dict(os.environ)
            holder_env.pop("XDG_RUNTIME_DIR", None)
            holder = subprocess.Popen(
                [sys.executable, "-c", holder_code, str(socket_path), str(pidfile)],
                env=holder_env,
            )

            def stop_holder() -> None:
                if holder.poll() is None:
                    holder.kill()
                holder.wait(timeout=5)
            self.addCleanup(stop_holder)
            deadline = time.monotonic() + 5
            while not pidfile.exists() and time.monotonic() < deadline:
                time.sleep(0.02)
            self.assertTrue(pidfile.exists(), "socket holder did not start")
            command = [
                "bash", "-c",
                'source "$1"; wait_private_socket_unbound "$2" 1',
                "bash", str(helper), str(socket_path),
            ]
            bound = subprocess.run(
                command, capture_output=True, text=True, timeout=10,
                env=self.env,
            )
            self.assertEqual(bound.returncode, 1, bound.stdout + bound.stderr)
            stop_holder()
            released = subprocess.run(
                command, capture_output=True, text=True, timeout=10,
                env=self.env,
            )
            self.assertEqual(released.returncode, 0, released.stdout + released.stderr)
            invalid = subprocess.run(
                [
                    "bash", "-c",
                    'source "$1"; wait_private_socket_unbound relative 1',
                    "bash", str(helper),
                ],
                capture_output=True, text=True, timeout=10, env=self.env,
            )
            self.assertEqual(
                invalid.returncode, 2, invalid.stdout + invalid.stderr,
            )

    def test_private_process_scanners_fail_closed_on_unexpected_environ_errors(self) -> None:
        nested = RUNTIME / "nested-plasma-check.sh"
        text = nested.read_text(encoding="utf-8")
        start = text.index("reap_private_runtime() {")
        end = text.index("\n}\n", start) + 3
        nested_scanner = self.tmp / "nested-scanner.sh"
        nested_scanner.write_text(text[start:end], encoding="utf-8")
        site = self.tmp / "scanner-site"
        site.mkdir()
        (site / "sitecustomize.py").write_text(
            "import builtins, os\n"
            "_real_open = builtins.open\n"
            "_target = f\"/proc/{os.environ['GC_TEST_FAULT_PID']}/environ\"\n"
            "_errno = int(os.environ['GC_TEST_FAULT_ERRNO'])\n"
            "def _open(file, *args, **kwargs):\n"
            "    if os.fspath(file) == _target:\n"
            "        raise OSError(_errno, os.strerror(_errno))\n"
            "    return _real_open(file, *args, **kwargs)\n"
            "builtins.open = _open\n",
            encoding="utf-8",
        )
        pybin = self.tmp / "scanner-pybin"
        pybin.mkdir()
        write_executable(
            pybin / "python3",
            "#!/usr/bin/env bash\nexec \"$GC_TEST_REAL_PYTHON\" \"$@\"\n",
        )
        target = subprocess.Popen(["sleep", "30"], env=dict(os.environ))

        def stop_target() -> None:
            if target.poll() is None:
                target.kill()
            target.wait(timeout=5)

        self.addCleanup(stop_target)
        runtime_dir = self.tmp / "private-runtime"
        private = RUNTIME / "private-session.sh"
        scanners = {
            "shared": (
                'source "$1"; gc_reap_private_processes "$2" 0',
                [str(private), str(runtime_dir)],
            ),
            "nested": (
                'source "$1"; reap_private_runtime "$2" 0',
                [str(nested_scanner), str(runtime_dir)],
            ),
        }
        for scanner, (body, args) in scanners.items():
            for fault_errno, expected in (
                (errno.ENOENT, 0),
                (errno.ESRCH, 0),
                (errno.EACCES, 0),
                (errno.EPERM, 0),
                (errno.EIO, 2),
            ):
                with self.subTest(scanner=scanner, fault_errno=fault_errno):
                    env = dict(self.env)
                    env.update({
                        "PATH": f"{pybin}:{self.env['PATH']}",
                        "PYTHONPATH": str(site),
                        "GC_TEST_REAL_PYTHON": sys.executable,
                        "GC_TEST_FAULT_PID": str(target.pid),
                        "GC_TEST_FAULT_ERRNO": str(fault_errno),
                    })
                    result = subprocess.run(
                        ["bash", "-c", body, "bash", *args],
                        capture_output=True, text=True, timeout=10, env=env,
                    )
                    self.assertEqual(
                        result.returncode, expected,
                        result.stdout + result.stderr,
                    )
                    if expected != 0:
                        self.assertIn("cannot read /proc", result.stderr)

    def test_dense_and_installed_inner_cleanup_reaps_term_ignoring_child(self) -> None:
        kwin_stub = r"""#!/usr/bin/env bash
if [[ ${1:-} == --version ]]; then
  echo "kwin_wayland 6.8.4"
  exit 0
fi
socket=
while (($#)); do
  case "$1" in
    --socket) socket=$2; shift 2 ;;
    *) shift ;;
  esac
done
trap '' TERM
if [[ -n ${GC_TEST_KWIN_PIDFILE:-} ]]; then
  printf '%s\n' "$$" > "$GC_TEST_KWIN_PIDFILE"
fi
/usr/bin/python3 - "$XDG_RUNTIME_DIR/$socket" <<'PY'
import socket, sys
s = socket.socket(socket.AF_UNIX)
s.bind(sys.argv[1])
s.listen(1)
PY
while true; do sleep 1; done
"""
        for script, args in (
            ("installed-plasma-smoke.sh", ["BUILD", "EVIDENCE"]),
            ("measure-dense-plasma.sh",
             ["BUILD", "EVIDENCE", "survey", "1", "--visual-parity"]),
        ):
            with self.subTest(script=script):
                build = self.tmp / f"build-{script}"
                build.mkdir()
                evidence = self.tmp / f"evidence-{script}"
                pidfile = self.tmp / f"kwin-{script}.pid"
                write_executable(self.bin / "kwin_wayland", kwin_stub)
                write_executable(
                    self.bin / "kscreen-doctor",
                    "#!/usr/bin/env bash\nexit 1\n",
                )

                def stop_kwin(path: Path = pidfile) -> None:
                    if not path.exists():
                        return
                    try:
                        pid = int(path.read_text(encoding="utf-8").strip())
                    except ValueError:
                        return
                    if process_alive(pid):
                        os.kill(pid, signal.SIGKILL)

                self.addCleanup(stop_kwin)
                actual_args = [
                    str(build) if arg == "BUILD" else
                    str(evidence) if arg == "EVIDENCE" else arg
                    for arg in args
                ]
                result = self.run_script(
                    script, actual_args, timeout=10,
                    env_overrides={
                        "GC_TEST_DBUS_MODE": "exec",
                        "GC_TEST_KWIN_PIDFILE": str(pidfile),
                    },
                )
                self.assertNotEqual(
                    result.returncode, 0, result.stdout + result.stderr,
                )
                self.assertTrue(pidfile.exists(), result.stdout + result.stderr)
                kwin_pid = int(pidfile.read_text(encoding="utf-8").strip())
                self.wait_dead(kwin_pid)
                env = self.bus_env()
                if script == "installed-plasma-smoke.sh":
                    self.assert_private_root_removed(env["HOME"])
                else:
                    self.assert_private_root_removed(env["HOME"], levels=2)
                self.assertIn(
                    "PASS teardown",
                    (evidence / "teardown.txt").read_text(encoding="utf-8"),
                )
                source = (RUNTIME / script).read_text(encoding="utf-8")
                self.assertNotIn('kill "${children[@]}"', source)
                self.assertNotIn("wait || true", source)

    def _nondumpable_kwin_stub(self) -> str:
        return (
            f"#!{sys.executable}\n"
            "import ctypes, os, signal, socket, sys, time\n"
            "if '--version' in sys.argv:\n"
            "    print('kwin_wayland 6.8.4')\n"
            "    sys.exit(0)\n"
            "socket_name = None\n"
            "args = sys.argv[1:]\n"
            "while args:\n"
            "    if args[0] == '--socket':\n"
            "        socket_name = args[1]\n"
            "        args = args[2:]\n"
            "    else:\n"
            "        args = args[1:]\n"
            "libc = ctypes.CDLL(None, use_errno=True)\n"
            "if libc.prctl(4, 0, 0, 0, 0) != 0:\n"
            "    raise SystemExit('PR_SET_DUMPABLE failed')\n"
            "signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
            "if os.environ.get('GC_TEST_KWIN_PIDFILE'):\n"
            "    with open(os.environ['GC_TEST_KWIN_PIDFILE'], 'w') as handle:\n"
            "        handle.write(str(os.getpid()))\n"
            "server = socket.socket(socket.AF_UNIX)\n"
            "server.bind(os.path.join(os.environ['XDG_RUNTIME_DIR'], socket_name))\n"
            "server.listen(1)\n"
            "while True:\n"
            "    time.sleep(1)\n"
        )

    def test_reaper_reaps_nondumpable_member_of_verified_session(self) -> None:
        private = RUNTIME / "private-session.sh"
        runtime_dir = self.tmp / "nondump-runtime"
        runtime_dir.mkdir()
        child_pidfile = self.tmp / "nondump.pid"
        ready = self.tmp / "nondump.ready"
        child_code = (
            "import ctypes, os, signal, time\n"
            "libc = ctypes.CDLL(None, use_errno=True)\n"
            "if libc.prctl(4, 0, 0, 0, 0) != 0:\n"
            "    raise OSError(ctypes.get_errno(), 'PR_SET_DUMPABLE')\n"
            "signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
            "with open(os.environ['GC_TEST_READY'], 'w') as handle:\n"
            "    handle.write(str(os.getpid()))\n"
            "while True:\n"
            "    time.sleep(1)\n"
        )
        leader_code = (
            "import os, subprocess, sys\n"
            "child = subprocess.Popen([sys.executable, '-c', "
            "os.environ['GC_TEST_CHILD_CODE']])\n"
            "with open(os.environ['GC_TEST_PIDFILE'], 'w') as handle:\n"
            "    handle.write(str(child.pid))\n"
        )
        env = dict(self.env)
        env.update({
            "XDG_RUNTIME_DIR": str(runtime_dir),
            "GC_TEST_CHILD_CODE": child_code,
            "GC_TEST_PIDFILE": str(child_pidfile),
            "GC_TEST_READY": str(ready),
        })
        leader = subprocess.Popen(
            [sys.executable, "-c", leader_code],
            env=env, preexec_fn=os.setsid,
        )
        session_id = leader.pid
        leader_fields = Path(f"/proc/{session_id}/stat").read_text(
            encoding="utf-8",
        ).rsplit(")", 1)[1].split()
        session_token = f"{session_id}:{leader_fields[19]}"
        self.assertEqual(leader.wait(timeout=5), 0)
        deadline = time.monotonic() + 5
        while not ready.exists() and time.monotonic() < deadline:
            time.sleep(0.02)
        self.assertTrue(ready.exists(), "nondumpable child did not start")
        child_pid = int(child_pidfile.read_text(encoding="utf-8"))

        def stop_child() -> None:
            if process_alive(child_pid):
                os.kill(child_pid, signal.SIGKILL)
        self.addCleanup(stop_child)
        self.assertEqual(os.getsid(child_pid), session_id)
        with self.assertRaises(PermissionError):
            Path(f"/proc/{child_pid}/environ").read_bytes()

        live_env = dict(os.environ)
        live_env.pop("XDG_RUNTIME_DIR", None)
        live = subprocess.Popen(["sleep", "30"], env=live_env)

        def stop_live() -> None:
            if live.poll() is None:
                live.kill()
            live.wait(timeout=5)
        self.addCleanup(stop_live)
        result = subprocess.run(
            [
                "bash", "-c",
                'source "$1"; gc_reap_private_processes "$2" 2 "" "$3"',
                "bash", str(private), str(runtime_dir), str(session_id),
            ],
            capture_output=True, text=True, timeout=10, env=self.env,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.wait_dead(child_pid)
        self.assertIsNone(
            live.poll(), "process in an unrelated session was signalled",
        )

    def test_remove_private_root_requires_socket_unbound(self) -> None:
        private = RUNTIME / "private-session.sh"
        with tempfile.TemporaryDirectory(dir=self.tmp) as tmp:
            base = Path(tmp)
            root = base / "private"
            runtime_dir = root / "run"
            runtime_dir.mkdir(parents=True)
            socket_path = runtime_dir / "gc-test-socket"
            pidfile = base / "holder.pid"
            holder_code = (
                "import os, socket, sys, time\n"
                "server = socket.socket(socket.AF_UNIX)\n"
                "server.bind(sys.argv[1])\n"
                "server.listen(1)\n"
                "with open(sys.argv[2], 'w') as handle:\n"
                "    handle.write(str(os.getpid()))\n"
                "while True:\n"
                "    time.sleep(1)\n"
            )
            holder_env = dict(os.environ)
            holder_env.pop("XDG_RUNTIME_DIR", None)
            holder = subprocess.Popen(
                [sys.executable, "-c", holder_code, str(socket_path), str(pidfile)],
                env=holder_env,
            )

            def stop_holder() -> None:
                if holder.poll() is None:
                    holder.kill()
                holder.wait(timeout=5)
            self.addCleanup(stop_holder)
            deadline = time.monotonic() + 5
            while not pidfile.exists() and time.monotonic() < deadline:
                time.sleep(0.02)
            self.assertTrue(pidfile.exists(), "socket holder did not start")
            report = base / "report" / "teardown.txt"
            command = [
                "bash", "-c",
                'source "$1"; gc_remove_private_root "$2" "$3" "$4" 1 "" "$5"',
                "bash", str(private), str(runtime_dir), str(root),
                str(report), str(socket_path),
            ]
            failed = subprocess.run(
                command, capture_output=True, text=True, timeout=10,
                env=self.env,
            )
            self.assertNotEqual(failed.returncode, 0, failed.stdout + failed.stderr)
            self.assertTrue(root.exists(), "root removed while socket was bound")
            text = report.read_text(encoding="utf-8")
            self.assertIn("FAIL teardown", text)
            self.assertIn("socket", text)
            self.assertIn("private root preserved", text)
            self.assertIn("RESULT: FAIL", text)

            stop_holder()
            succeeded = subprocess.run(
                command, capture_output=True, text=True, timeout=10,
                env=self.env,
            )
            self.assertEqual(
                succeeded.returncode, 0,
                succeeded.stdout + succeeded.stderr,
            )
            self.assertFalse(root.exists(), "stale unbound socket blocked root removal")
            text = report.read_text(encoding="utf-8")
            self.assertIn("PASS teardown: private Wayland socket released", text)
            self.assertIn("RESULT: PASS", text)

    def test_installed_and_dense_reap_nondumpable_kwin_after_wait(self) -> None:
        for script, args in (
            ("installed-plasma-smoke.sh", ["BUILD", "EVIDENCE"]),
            ("measure-dense-plasma.sh",
             ["BUILD", "EVIDENCE", "survey", "1", "--visual-parity"]),
        ):
            with self.subTest(script=script):
                build = self.tmp / f"nd-build-{script}"
                build.mkdir()
                evidence = self.tmp / f"nd-evidence-{script}"
                pidfile = self.tmp / f"nd-kwin-{script}.pid"
                write_executable(
                    self.bin / "kwin_wayland", self._nondumpable_kwin_stub(),
                )
                write_executable(
                    self.bin / "kscreen-doctor",
                    "#!/usr/bin/env bash\nexit 1\n",
                )

                def stop_kwin(path: Path = pidfile) -> None:
                    if not path.exists():
                        return
                    try:
                        pid = int(path.read_text(encoding="utf-8").strip())
                    except ValueError:
                        return
                    if process_alive(pid):
                        os.kill(pid, signal.SIGKILL)
                self.addCleanup(stop_kwin)
                actual_args = [
                    str(build) if arg == "BUILD" else
                    str(evidence) if arg == "EVIDENCE" else arg
                    for arg in args
                ]
                result = self.run_script(
                    script, actual_args, timeout=15,
                    env_overrides={
                        "GC_TEST_DBUS_MODE": "exec",
                        "GC_TEST_KWIN_PIDFILE": str(pidfile),
                    },
                )
                self.assertNotEqual(
                    result.returncode, 0, result.stdout + result.stderr,
                )
                self.assertTrue(pidfile.exists(), result.stdout + result.stderr)
                kwin_pid = int(pidfile.read_text(encoding="utf-8").strip())
                self.wait_dead(kwin_pid)
                env = self.bus_env()
                if script == "installed-plasma-smoke.sh":
                    self.assert_private_root_removed(env["HOME"])
                else:
                    self.assert_private_root_removed(env["HOME"], levels=2)
                    run_teardown = (evidence / "parity" / "teardown.txt").read_text(
                        encoding="utf-8",
                    )
                    self.assertIn("PASS teardown", run_teardown)
                    self.assertIn(
                        "PASS teardown: private Wayland socket released",
                        run_teardown,
                    )
                teardown = (evidence / "teardown.txt").read_text(encoding="utf-8")
                self.assertIn("PASS teardown", teardown)
                self.assertIn(
                    "PASS teardown: private Wayland socket released", teardown,
                )

    def test_installed_and_dense_interrupt_reap_nondumpable_kwin(self) -> None:
        for script, args in (
            ("installed-plasma-smoke.sh", ["BUILD", "EVIDENCE"]),
            ("measure-dense-plasma.sh",
             ["BUILD", "EVIDENCE", "survey", "1", "--visual-parity"]),
        ):
            with self.subTest(script=script):
                build = self.tmp / f"int-build-{script}"
                build.mkdir()
                evidence = self.tmp / f"int-evidence-{script}"
                pidfile = self.tmp / f"int-kwin-{script}.pid"
                ready = self.tmp / f"int-ready-{script}"
                write_executable(
                    self.bin / "kwin_wayland", self._nondumpable_kwin_stub(),
                )
                write_executable(
                    self.bin / "kscreen-doctor",
                    "#!/usr/bin/env bash\n"
                    'printf ready > "$GC_TEST_HANG_READY"\n'
                    "exec sleep 120\n",
                )

                def stop_kwin(path: Path = pidfile) -> None:
                    if not path.exists():
                        return
                    try:
                        pid = int(path.read_text(encoding="utf-8").strip())
                    except ValueError:
                        return
                    if process_alive(pid):
                        os.kill(pid, signal.SIGKILL)
                self.addCleanup(stop_kwin)
                actual_args = [
                    str(build) if arg == "BUILD" else
                    str(evidence) if arg == "EVIDENCE" else arg
                    for arg in args
                ]
                env = dict(self.env)
                env.update({
                    "GC_TEST_DBUS_MODE": "exec",
                    "GC_TEST_KWIN_PIDFILE": str(pidfile),
                    "GC_TEST_HANG_READY": str(ready),
                })
                proc = subprocess.Popen(
                    ["bash", str(RUNTIME / script), *actual_args],
                    stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                    text=True, env=env,
                )
                self.addCleanup(
                    lambda p=proc: p.poll() is None and p.kill(),
                )
                deadline = time.monotonic() + 10
                while (
                    (not ready.exists() or not pidfile.exists())
                    and time.monotonic() < deadline
                ):
                    time.sleep(0.02)
                self.assertTrue(ready.exists(), "hanging command did not start")
                self.assertTrue(pidfile.exists(), "nondumpable kwin did not start")
                kwin_pid = int(pidfile.read_text(encoding="utf-8").strip())
                with self.assertRaises(PermissionError):
                    Path(f"/proc/{kwin_pid}/environ").read_bytes()
                proc.send_signal(signal.SIGTERM)
                proc.communicate(timeout=15)
                self.assertNotEqual(proc.returncode, 0)
                self.wait_dead(kwin_pid)
                recorded = self.bus_env()
                if script == "installed-plasma-smoke.sh":
                    self.assert_private_root_removed(recorded["HOME"])
                else:
                    self.assert_private_root_removed(
                        recorded["HOME"], levels=2,
                    )
                    run_teardown = (evidence / "parity" / "teardown.txt").read_text(
                        encoding="utf-8",
                    )
                    self.assertIn("PASS teardown", run_teardown)
                teardown = (evidence / "teardown.txt").read_text(encoding="utf-8")
                self.assertIn("PASS teardown", teardown)

    def test_installed_and_dense_fail_closed_when_private_socket_stays_bound(
        self,
    ) -> None:
        for script, args in (
            ("installed-plasma-smoke.sh", ["BUILD", "EVIDENCE"]),
            ("measure-dense-plasma.sh",
             ["BUILD", "EVIDENCE", "survey", "1", "--visual-parity"]),
        ):
            with self.subTest(script=script):
                build = self.tmp / f"sock-build-{script}"
                build.mkdir()
                evidence = self.tmp / f"sock-evidence-{script}"
                holder_pidfile = self.tmp / f"sock-holder-{script}.pid"
                kwin_stub = (
                    f"#!{sys.executable}\n"
                    "import os, subprocess, sys, time\n"
                    "if '--version' in sys.argv:\n"
                    "    print('kwin_wayland 6.8.4')\n"
                    "    sys.exit(0)\n"
                    "socket_name = None\n"
                    "args = sys.argv[1:]\n"
                    "while args:\n"
                    "    if args[0] == '--socket':\n"
                    "        socket_name = args[1]\n"
                    "        args = args[2:]\n"
                    "    else:\n"
                    "        args = args[1:]\n"
                    "path = os.path.join(os.environ['XDG_RUNTIME_DIR'], socket_name)\n"
                    "env = {k: v for k, v in os.environ.items() "
                    "if k != 'XDG_RUNTIME_DIR'}\n"
                    "code = (\n"
                    "    'import os, socket, sys, time\\n'\n"
                    "    'server = socket.socket(socket.AF_UNIX)\\n'\n"
                    "    'server.bind(sys.argv[1])\\n'\n"
                    "    'server.listen(1)\\n'\n"
                    "    'with open(sys.argv[2], \"w\") as handle:\\n'\n"
                    "    '    handle.write(str(os.getpid()))\\n'\n"
                    "    'while True:\\n'\n"
                    "    '    time.sleep(1)\\n'\n"
                    ")\n"
                    "subprocess.Popen(\n"
                    "    [sys.executable, '-c', code, path, "
                    "os.environ['GC_TEST_HOLDER_PIDFILE']],\n"
                    "    env=env, start_new_session=True,\n"
                    ")\n"
                    "deadline = time.monotonic() + 5\n"
                    "while not os.path.exists(os.environ['GC_TEST_HOLDER_PIDFILE']) "
                    "and time.monotonic() < deadline:\n"
                    "    time.sleep(0.02)\n"
                )
                write_executable(self.bin / "kwin_wayland", kwin_stub)
                write_executable(
                    self.bin / "kscreen-doctor",
                    "#!/usr/bin/env bash\nexit 1\n",
                )

                def stop_holder(path: Path = holder_pidfile) -> None:
                    if not path.exists():
                        return
                    try:
                        pid = int(path.read_text(encoding="utf-8").strip())
                    except ValueError:
                        return
                    if process_alive(pid):
                        os.kill(pid, signal.SIGKILL)
                self.addCleanup(stop_holder)
                actual_args = [
                    str(build) if arg == "BUILD" else
                    str(evidence) if arg == "EVIDENCE" else arg
                    for arg in args
                ]
                result = self.run_script(
                    script, actual_args, timeout=25,
                    env_overrides={
                        "GC_TEST_DBUS_MODE": "exec",
                        "GC_TEST_HOLDER_PIDFILE": str(holder_pidfile),
                    },
                )
                self.assertNotEqual(
                    result.returncode, 0, result.stdout + result.stderr,
                )
                self.assertTrue(
                    holder_pidfile.exists(),
                    result.stdout + result.stderr,
                )
                env = self.bus_env()
                root = Path(env["HOME"])
                if script == "installed-plasma-smoke.sh":
                    root = root.parent
                else:
                    root = root.parent.parent
                self.assertTrue(root.exists(), "root removed while socket was bound")
                teardown = (evidence / "teardown.txt").read_text(encoding="utf-8")
                self.assertIn("FAIL teardown", teardown)
                self.assertIn("socket", teardown)
                self.assertIn("private root preserved", teardown)
                self.assertIn("RESULT: FAIL", teardown)


if __name__ == "__main__":
    unittest.main()
