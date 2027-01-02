# Shared disposable-session helpers for runtime measurement scripts.
# Source this file; callers keep their own CLI and evidence layout.

gc_prepare_private_dirs() {
    local dir
    if (( $# == 0 )); then
        echo "gc_prepare_private_dirs: no directories supplied" >&2
        return 2
    fi
    # Validate every path before creating anything so a failed substitution
    # can never turn "$root/run" into "/run" (or touch any other system path).
    for dir in "$@"; do
        if [[ -z $dir || $dir == / ]]; then
            echo "gc_prepare_private_dirs: refusing unsafe directory: '$dir'" >&2
            return 2
        fi
    done
    for dir in "$@"; do
        if ! mkdir -m 700 -p -- "$dir"; then
            echo "gc_prepare_private_dirs: cannot create directory: $dir" >&2
            return 1
        fi
    done
    for dir in "$@"; do
        if ! chmod 700 -- "$dir"; then
            echo "gc_prepare_private_dirs: cannot secure directory: $dir" >&2
            return 1
        fi
    done
    return 0
}

# Run a host-tool version probe under a disposable environment with an
# offscreen Qt platform so headless outer profiles never touch a live display.
gc_run_host_probe() { # <probe-root> <command...>
    local root="${1:-}"
    shift
    if [[ -z $root || $root == / ]]; then
        echo "gc_run_host_probe: refusing unsafe probe root: '$root'" >&2
        return 2
    fi
    if ! gc_prepare_private_dirs "$root" "$root/home" "$root/config" \
            "$root/data" "$root/cache" "$root/state" "$root/run"; then
        return 1
    fi
    env -u DISPLAY -u WAYLAND_DISPLAY -u DBUS_SESSION_BUS_ADDRESS \
        -u DBUS_STARTER_ADDRESS -u DBUS_STARTER_BUS_TYPE \
        -u QML_IMPORT_PATH -u QML2_IMPORT_PATH -u QT_QUICK_BACKEND \
        -u KDE_FULL_SESSION -u XDG_CURRENT_DESKTOP -u XDG_SESSION_TYPE \
        QT_QPA_PLATFORM=offscreen QT_NO_XDG_DESKTOP_PORTAL=1 \
        HOME="$root/home" \
        XDG_CONFIG_HOME="$root/config" \
        XDG_DATA_HOME="$root/data" \
        XDG_CACHE_HOME="$root/cache" \
        XDG_STATE_HOME="$root/state" \
        XDG_RUNTIME_DIR="$root/run" \
        XDG_CONFIG_DIRS=/etc/xdg \
        XDG_DATA_DIRS=/usr/local/share:/usr/share \
        "$@"
}

# Read the session id of a process from /proc without following symlinks.
gc_session_id_of() { # <pid>
    local pid="${1:-}" line rest state ppid pgrp session _
    [[ $pid =~ ^[1-9][0-9]*$ ]] || return 1
    line=$(< "/proc/$pid/stat") || return 1
    rest=${line##*) }
    read -r state ppid pgrp session _ <<<"$rest"
    [[ $session =~ ^[1-9][0-9]*$ ]] || return 1
    printf '%s\n' "$session"
}

# Freshly scan /proc for processes whose private XDG_RUNTIME_DIR matches or
# whose session is the verified fresh setsid session created by this harness,
# open a pidfd to pin each identity, re-verify membership through that pidfd's
# process before signalling, and send the signal through the pidfd. Never
# signal a PID retained from an earlier scan. Exit 0 only when the scan
# succeeds and no matching process remains; exit 1 lists survivors on stdout;
# exit 2 reports a scanner error.
gc_reap_private_processes() { # <runtime-dir> [timeout-seconds] [exclude-pid] [session-id]
    local runtime_dir="${1:-}"
    if [[ -z $runtime_dir || $runtime_dir != /* || $runtime_dir == / ]]; then
        echo "gc_reap_private_processes: refusing invalid runtime directory: '$runtime_dir'" >&2
        return 2
    fi
    env -u XDG_RUNTIME_DIR GC_PRIVATE_SCANNER=1 \
        python3 - "$runtime_dir" "${2:-3}" "${3:-}" "${4:-}" <<'PY'
import errno
import os
import signal
import sys
import time

runtime_dir = sys.argv[1]
timeout = float(sys.argv[2])
exclude_pid = int(sys.argv[3]) if sys.argv[3] else None
try:
    session_id = int(sys.argv[4]) if sys.argv[4] else None
except ValueError:
    sys.stderr.write("gc_reap_private_processes: invalid session id\n")
    raise SystemExit(2)
needle = ("XDG_RUNTIME_DIR=" + runtime_dir).encode()
scanner_marker = b"GC_PRIVATE_SCANNER=1"
my_uid = os.getuid()


def ancestors():
    excluded = set()
    pid = os.getpid()
    while pid > 1 and pid not in excluded:
        excluded.add(pid)
        try:
            with open(f"/proc/{pid}/stat", "rb") as handle:
                rest = handle.read().rsplit(b")", 1)[1].split()
            pid = int(rest[1])
        except (OSError, IndexError, ValueError):
            break
    excluded.add(1)
    return excluded


EXCLUDED = ancestors()
if exclude_pid is not None:
    EXCLUDED.add(exclude_pid)

if session_id is not None:
    if session_id <= 1:
        sys.stderr.write(
            f"gc_reap_private_processes: invalid session id: {session_id}\n"
        )
        raise SystemExit(2)
    # The session id was captured from a fresh private setsid leader. If the
    # leader is still present, verify that identity before matching membership;
    # the leader may already have exited after an ordinary wait.
    try:
        leader_uid = os.stat(f"/proc/{session_id}").st_uid
    except OSError as exc:
        if exc.errno not in (errno.ENOENT, errno.ESRCH):
            sys.stderr.write(
                f"gc_reap_private_processes: cannot verify session leader "
                f"{session_id}: {exc}\n"
            )
            raise SystemExit(2)
    else:
        try:
            leader_sid = os.getsid(session_id)
        except OSError as exc:
            if exc.errno not in (errno.ENOENT, errno.ESRCH):
                sys.stderr.write(
                    f"gc_reap_private_processes: cannot verify session leader "
                    f"{session_id}: {exc}\n"
                )
                raise SystemExit(2)
        else:
            if leader_sid != session_id or leader_uid != my_uid:
                sys.stderr.write(
                    f"gc_reap_private_processes: unverified session leader: "
                    f"{session_id}\n"
                )
                raise SystemExit(2)


def process_dead(pid):
    try:
        with open(f"/proc/{pid}/stat", "rb") as handle:
            rest = handle.read().rsplit(b")", 1)[1].split()
    except OSError as exc:
        if exc.errno in (errno.ENOENT, errno.ESRCH):
            return True
        sys.stderr.write(
            f"gc_reap_private_processes: cannot read /proc/{pid}/stat: {exc}\n"
        )
        raise SystemExit(2)
    return rest and rest[0] in (b"Z", b"X")


def same_uid(pid):
    try:
        return os.stat(f"/proc/{pid}").st_uid == my_uid
    except OSError as exc:
        if exc.errno in (errno.ENOENT, errno.ESRCH, errno.EACCES, errno.EPERM):
            return False
        sys.stderr.write(
            f"gc_reap_private_processes: cannot stat /proc/{pid}: {exc}\n"
        )
        raise SystemExit(2)


def is_private(pid):
    if process_dead(pid) or not same_uid(pid):
        return False
    try:
        with open(f"/proc/{pid}/environ", "rb") as handle:
            environ = handle.read()
    except OSError as exc:
        # A process may vanish during the scan, and a nondumpable process's
        # environment is inaccessible even to its owner. Any other read
        # failure is unexpected and must fail closed rather than look clean.
        if exc.errno not in (errno.ENOENT, errno.ESRCH, errno.EACCES, errno.EPERM):
            sys.stderr.write(
                f"gc_reap_private_processes: cannot read /proc/{pid}/environ: "
                f"{exc}\n"
            )
            raise SystemExit(2)
    else:
        entries = environ.split(b"\0")
        if scanner_marker in entries:
            return False
        if needle in entries:
            return True
    if session_id is None:
        return False
    try:
        return os.getsid(pid) == session_id
    except OSError as exc:
        if exc.errno in (errno.ENOENT, errno.ESRCH):
            return False
        sys.stderr.write(
            f"gc_reap_private_processes: cannot read session of /proc/{pid}: "
            f"{exc}\n"
        )
        raise SystemExit(2)


def scan():
    found = []
    try:
        entries = os.listdir("/proc")
    except OSError as exc:
        sys.stderr.write(f"gc_reap_private_processes: cannot scan /proc: {exc}\n")
        raise SystemExit(2)
    for name in entries:
        if not name.isdigit():
            continue
        pid = int(name)
        if pid in EXCLUDED:
            continue
        if is_private(pid):
            found.append(pid)
    return found


def send_pidfd(pid, sig):
    try:
        fd = os.pidfd_open(pid, 0)
    except OSError:
        return False
    try:
        # The pidfd pins this exact process identity. Re-check private
        # membership after opening it, then signal through the fd.
        if not is_private(pid):
            return False
        if hasattr(signal, "pidfd_send_signal"):
            signal.pidfd_send_signal(fd, sig)
        else:
            import ctypes
            libc = ctypes.CDLL(None, use_errno=True)
            if libc.syscall(424, fd, int(sig), None, 0) != 0:
                err = ctypes.get_errno()
                if err != errno.ESRCH:
                    raise OSError(err, os.strerror(err))
        return True
    except OSError:
        return False
    finally:
        os.close(fd)


initial = scan()
if not initial:
    raise SystemExit(0)

for pid in initial:
    send_pidfd(pid, signal.SIGTERM)

term_deadline = time.monotonic() + min(0.5, max(0.05, timeout / 4))
while time.monotonic() < term_deadline:
    if not scan():
        raise SystemExit(0)
    time.sleep(0.05)

deadline = time.monotonic() + timeout
while True:
    current = scan()
    if not current:
        raise SystemExit(0)
    for pid in current:
        send_pidfd(pid, signal.SIGKILL)
    if time.monotonic() >= deadline:
        left = scan()
        if not left:
            raise SystemExit(0)
        sys.stdout.write(" ".join(str(pid) for pid in left) + "\n")
        raise SystemExit(1)
    time.sleep(0.05)
PY
}

# Independently confirm that a private Unix socket path is no longer bound.
# A stale socket inode that refuses connections is released; a listener in
# /proc/net/unix or a successful connect is not. Bounded by timeout-seconds.
gc_wait_private_socket_unbound() { # <socket-path> [timeout-seconds]
    local socket_path="${1:-}"
    if [[ -z $socket_path || $socket_path != /* || $socket_path == / ]]; then
        echo "gc_wait_private_socket_unbound: refusing invalid socket path: '$socket_path'" >&2
        return 2
    fi
    env -u XDG_RUNTIME_DIR GC_PRIVATE_SCANNER=1 \
        python3 - "$socket_path" "${2:-3}" <<'PY'
import errno
import socket
import sys
import time

path = sys.argv[1]
try:
    timeout = float(sys.argv[2])
except ValueError:
    sys.stderr.write("gc_wait_private_socket_unbound: invalid timeout\n")
    raise SystemExit(2)
if timeout < 0:
    sys.stderr.write("gc_wait_private_socket_unbound: invalid timeout\n")
    raise SystemExit(2)


def table_has_path():
    try:
        with open("/proc/net/unix", "r", encoding="utf-8", errors="surrogateescape") as handle:
            lines = handle.read().splitlines()[1:]
    except OSError as exc:
        sys.stderr.write(
            f"gc_wait_private_socket_unbound: cannot read /proc/net/unix: {exc}\n"
        )
        raise SystemExit(2)
    for line in lines:
        parts = line.split(None, 7)
        if len(parts) < 8:
            continue
        name = parts[7]
        if name == path or name == path + " (deleted)":
            return True
    return False


def is_bound():
    if table_has_path():
        return True
    probe = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    probe.settimeout(0.2)
    try:
        probe.connect(path)
        return True
    except OSError as exc:
        if exc.errno in (
            errno.ENOENT,
            errno.ECONNREFUSED,
            errno.ENOTSOCK,
            errno.EISDIR,
        ):
            return False
        if exc.errno == errno.EACCES:
            sys.stderr.write(
                f"gc_wait_private_socket_unbound: cannot probe socket: {exc}\n"
            )
            raise SystemExit(2)
        sys.stderr.write(
            f"gc_wait_private_socket_unbound: socket probe failed: {exc}\n"
        )
        raise SystemExit(2)
    finally:
        probe.close()


deadline = time.monotonic() + timeout
while True:
    if not is_bound():
        raise SystemExit(0)
    if time.monotonic() >= deadline:
        raise SystemExit(1)
    time.sleep(0.05)
PY
}

gc_write_private_teardown() { # <report> <root> <survivors> <removed|processes|preserved> [failure-detail] [socket-released]
    local report="$1" root="$2" survivors="$3" state="$4" detail="${5:-}"
    local socket_released="${6:-0}"
    local parent status=0 content
    parent=$(dirname -- "$report")
    if [[ ! -d $parent ]]; then
        mkdir -p -- "$parent" 2>/dev/null || true
    fi
    if [[ -n $survivors ]]; then
        content=$(printf 'FAIL teardown: leftover private processes remain: %s\nNOTE teardown: private root preserved: %s\nRESULT: FAIL' \
            "$survivors" "$root")
        status=1
    else
        case "$state" in
            removed)
                local socket_line=""
                if [[ $socket_released == 1 ]]; then
                    socket_line=$(printf 'PASS teardown: private Wayland socket released\n')
                fi
                content=$(printf 'PASS teardown: no private processes remain\n%sPASS teardown: private root removed\nRESULT: PASS' \
                    "$socket_line")
                ;;
            processes)
                local processes_socket_line=""
                if [[ $socket_released == 1 ]]; then
                    processes_socket_line=$(printf 'PASS teardown: private Wayland socket released\n')
                fi
                content=$(printf 'PASS teardown: no private processes remain\n%sRESULT: PASS' \
                    "$processes_socket_line")
                ;;
            *)
                if [[ -n $detail ]]; then
                    content=$(printf 'FAIL teardown: %s\nNOTE teardown: private root preserved: %s\nRESULT: FAIL' \
                        "$detail" "$root")
                else
                    content=$(printf 'FAIL teardown: private root preserved: %s\nRESULT: FAIL' \
                        "$root")
                fi
                status=1
                ;;
        esac
    fi
    if ! printf '%s\n' "$content" > "$report" 2>/dev/null; then
        echo "gc_write_private_teardown: cannot write report: $report" >&2
        return 1
    fi
    return "$status"
}

gc_remove_private_root() { # <runtime-dir> <root> <report> [timeout-seconds] [session-id] [socket-path]
    local runtime_dir="${1:-}" root="${2:-}" report="${3:?gc_remove_private_root: report required}"
    local timeout="${4:-3}" session_id="${5:-}" socket_path="${6:-}"
    local survivors="" reap_rc=0
    if [[ -z $root || $root != /* || $root == / ]]; then
        echo "gc_remove_private_root: refusing invalid private root: '$root'" >&2
        gc_write_private_teardown "$report" "${root:-<empty>}" "" preserved \
            "invalid private root" || true
        return 1
    fi
    survivors=$(gc_reap_private_processes "$runtime_dir" "$timeout" "" "$session_id") || reap_rc=$?
    if (( reap_rc != 0 )); then
        if [[ -n $survivors ]]; then
            gc_write_private_teardown "$report" "$root" "$survivors" preserved || true
        else
            gc_write_private_teardown "$report" "$root" "" preserved \
                "private process scanner failed (status $reap_rc)" || true
        fi
        return 1
    fi
    if [[ -n $survivors ]]; then
        gc_write_private_teardown "$report" "$root" "$survivors" preserved || true
        return 1
    fi
    local socket_released=0 socket_rc=0
    if [[ -n $socket_path ]]; then
        gc_wait_private_socket_unbound "$socket_path" "$timeout" || socket_rc=$?
        if (( socket_rc != 0 )); then
            if (( socket_rc == 1 )); then
                gc_write_private_teardown "$report" "$root" "" preserved \
                    "private Wayland socket still bound: $socket_path" || true
            else
                gc_write_private_teardown "$report" "$root" "" preserved \
                    "private socket scanner failed (status $socket_rc)" || true
            fi
            return 1
        fi
        socket_released=1
    fi
    if rm -rf -- "$root" 2>/dev/null && [[ ! -e $root ]]; then
        if ! gc_write_private_teardown "$report" "$root" "" removed "" "$socket_released"; then
            return 1
        fi
        return 0
    fi
    gc_write_private_teardown "$report" "$root" "" preserved \
        "private root deletion failed" || true
    return 1
}
