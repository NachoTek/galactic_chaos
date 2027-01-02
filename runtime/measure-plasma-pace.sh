#!/usr/bin/env bash
# runtime/measure-plasma-pace.sh — staged Plasma simulation pace matrix.
#
# Measures the real settings page -> WorldService SetSpeed/readback path with
# independent live-World and published progress, CPU and publication timing.
# Matrix: baseline (--density 0) and dense (--density 1200) workloads, each on
# one and two 1920x1080 DPR1 virtual Wayland outputs.
#
# Every run uses its own disposable dbus-run-session + private XDG tree, starts
# a nested kwin_wayland --virtual and plasmashell --no-respawn, installs the
# staged KPackage into the private data dir, warms up at persisted Speed=4,
# collects repeated equal windows, drives 20x through the real configGeneral
# QML settings page, and collects repeated equal windows again. It never
# touches the live session and tears down only its own process groups.
#
# Usage:
#   runtime/measure-plasma-pace.sh [--no-build] [--window-seconds S]
#                                  [--windows N] [--warmup S] [--settle S]
#                                  [--seed N] [--cases name,...] [--evidence DIR]
#
# Defaults: two fixed 12 s measurement windows per speed (--window-seconds 12,
# --windows 2). Explicit --window-seconds/--windows overrides remain available
# for diagnostics; they are recorded in host/meta and the same analyzer
# criteria apply, so a diagnostic override never silently weakens official
# acceptance.
#
# Cases default to baseline-1,baseline-2,dense-1,dense-2.
set -uo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=runtime/private-session.sh
source "$REPO/runtime/private-session.sh"
BUILD="$REPO/runtime/build"
STAGE="$REPO/runtime/stage"
QMLTESTRUNNER="/usr/lib/qt6/bin/qmltestrunner"
export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH"

# ---------------------------------------------------------------------------
# Inner run: one workload/topology inside a disposable session bus.
# ---------------------------------------------------------------------------
if [ "${GC_PACE_INNER:-0}" = 1 ]; then
    NESTED_PIDS=()
    LAST_PID=""
    PLASMA_PID=""
    MON_PID=""
    TEARDOWN_DONE=""
    TEARDOWN_RC=1
    PACE_BUS_DAEMON_PID=""
    run_dir="${GC_PACE_RUN_DIR:?}"
    stage="${GC_PACE_STAGE:-$STAGE}"
    seed="${GC_PACE_SEED:-24301}"
    density="${GC_PACE_DENSITY:?}"
    outputs="${GC_PACE_OUTPUTS:?}"
    workload="${GC_PACE_WORKLOAD:?}"
    window_seconds="${GC_PACE_WINDOW_SECONDS:-12}"
    window_count="${GC_PACE_WINDOWS:-2}"
    warmup="${GC_PACE_WARMUP:-2}"
    settle="${GC_PACE_SETTLE:-0}"

    nest="${GC_PACE_ROOT:?}"
    export XDG_RUNTIME_DIR="$nest/run"
    export XDG_CONFIG_HOME="$nest/config"
    export XDG_DATA_HOME="$nest/share"
    export XDG_CACHE_HOME="$nest/cache"
    export XDG_STATE_HOME="$nest/state"
    export HOME="$nest/home"
    mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$XDG_STATE_HOME" "$HOME"
    chmod 700 "$XDG_RUNTIME_DIR"
    export XDG_CONFIG_DIRS=/etc/xdg
    export XDG_DATA_DIRS=/usr/local/share:/usr/share
    export QT_NO_XDG_DESKTOP_PORTAL=1
    export WAYLAND_DISPLAY="gc-pace-runtime"
    export QT_QPA_PLATFORM=wayland
    export KDE_FULL_SESSION=true
    export XDG_CURRENT_DESKTOP=KDE
    export XDG_SESSION_TYPE=wayland
    unset DISPLAY DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE
    # Off-by-default pacing diagnostics: live/publication traces plus the
    # advanceTo step/thread-CPU/discarded-backlog trace. They change no state.
    export QT_LOGGING_RULES='galacticchaos.pacing.publication.debug=true;galacticchaos.pacing.world.debug=true;galacticchaos.pacing.advance.debug=true'
    export QT_FORCE_STDERR_LOGGING=1
    unset QML_IMPORT_PATH QML2_IMPORT_PATH
    ulimit -c 0

    start_group() {
        local timeout_s=600
        if [ "${1:-}" = --timeout ]; then
            timeout_s="$2"
            shift 2
        fi
        local log="$1"; shift
        local -a cmd=("$@")
        setsid timeout -k 10 "$timeout_s" "${cmd[@]}" > "$run_dir/$log.log" 2>&1 &
        LAST_PID=$!
        NESTED_PIDS+=("$LAST_PID")
    }
    stop_group() {
        local pid="${1:-}"
        [ -n "$pid" ] || return 0
        kill -TERM -- "-$pid" 2>/dev/null
        for _ in $(seq 1 30); do
            kill -0 -- "-$pid" 2>/dev/null || break
            sleep 0.1
        done
        kill -KILL -- "-$pid" 2>/dev/null
        for _ in $(seq 1 30); do
            kill -0 -- "-$pid" 2>/dev/null || break
            sleep 0.1
        done
        wait "$pid" 2>/dev/null
        return 0
    }
    bus_owner_pid() {
        gdbus call --session --dest org.freedesktop.DBus \
            --object-path /org/freedesktop/DBus \
            --method org.freedesktop.DBus.GetConnectionUnixProcessID "$1" 2>/dev/null \
            | sed -n 's/^(uint32 \([0-9]*\),)$/\1/p'
    }
    is_self_or_ancestor() { # exclude the scanner and harness/session ancestors
        local candidate="$1" cur="$$" depth=0 line rest state ppid
        while [ -n "$cur" ] && [ "$cur" != 0 ] && [ "$depth" -lt 64 ]; do
            [ "$candidate" = "$cur" ] && return 0
            line=""
            IFS= read -r line < "/proc/$cur/stat" || return 1
            rest=${line##*) }
            read -r state ppid _ <<< "$rest"
            [ -n "${ppid:-}" ] || return 1
            cur="$ppid"
            depth=$((depth + 1))
        done
        return 1
    }
    remaining_private_processes() {
        local needle_rt="XDG_RUNTIME_DIR=$XDG_RUNTIME_DIR"
        local needle_bus="DBUS_SESSION_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS"
        local d pid entry found
        for d in /proc/[0-9]*; do
            pid=${d#/proc/}
            [ "$pid" = "$$" ] && continue
            [ "$pid" = "${BASHPID:-$$}" ] && continue
            [ "$pid" = "${PPID:-0}" ] && continue
            [ "$pid" = "${PACE_BUS_DAEMON_PID:-}" ] && continue
            is_self_or_ancestor "$pid" && continue
            [ -r "$d/environ" ] || continue
            found=0
            {
                while IFS= read -r -d '' entry; do
                    if [ "$entry" = "$needle_rt" ] || [ "$entry" = "$needle_bus" ]; then
                        found=1
                        break
                    fi
                done
            } 2>/dev/null < "$d/environ"
            [ "$found" = 1 ] && echo "$pid"
        done
    }
    teardown() {
        [ -n "$TEARDOWN_DONE" ] && return "$TEARDOWN_RC"
        TEARDOWN_DONE=1
        trap - EXIT INT TERM
        local tfile="$run_dir/teardown.txt"
        : > "$tfile"
        local failed=0
        if [ -n "$MON_PID" ]; then
            kill -TERM "$MON_PID" 2>/dev/null
            sleep 0.2
            kill -KILL "$MON_PID" 2>/dev/null
            wait "$MON_PID" 2>/dev/null
        fi
        local svc_pid
        svc_pid=$(bus_owner_pid org.nachotek.GalacticChaos.WorldService)
        if [ -n "$svc_pid" ]; then
            kill -TERM "$svc_pid" 2>/dev/null
            sleep 0.2
            kill -KILL "$svc_pid" 2>/dev/null
        fi
        for pid in ${NESTED_PIDS[@]+"${NESTED_PIDS[@]}"}; do
            stop_group "$pid"
        done
        sleep 0.3
        local reaped
        reaped=$(remaining_private_processes)
        if [ -n "$reaped" ]; then
            for pid in $reaped; do
                kill -TERM "$pid" 2>/dev/null
            done
            sleep 0.3
            for pid in $reaped; do
                kill -KILL "$pid" 2>/dev/null
            done
            sleep 0.3
        fi
        local leftovers
        leftovers=$(remaining_private_processes)
        if [ -n "$leftovers" ]; then
            echo "FAIL teardown: leftover private processes remain: $leftovers" >> "$tfile"
            failed=1
        else
            echo "PASS teardown: no private processes remain" >> "$tfile"
            [ -n "$reaped" ] && echo "NOTE teardown: reaped private helpers: $reaped" >> "$tfile"
        fi
        local sock="$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
        if fuser -s "$sock" 2>/dev/null; then
            echo "FAIL teardown: private Wayland socket still held" >> "$tfile"
            failed=1
        elif [ -e "$sock" ]; then
            rm -f "$sock" 2>/dev/null || true
            if [ -e "$sock" ]; then
                echo "FAIL teardown: private Wayland socket remains: $sock" >> "$tfile"
                failed=1
            else
                echo "PASS teardown: private Wayland socket released" >> "$tfile"
            fi
        else
            echo "PASS teardown: private Wayland socket released" >> "$tfile"
        fi
        if [ "$failed" = 0 ]; then
            echo "RESULT: PASS" >> "$tfile"
            TEARDOWN_RC=0
            rm -rf "$nest" 2>/dev/null || true
        else
            echo "RESULT: FAIL" >> "$tfile"
            echo "teardown failed; private root preserved: $nest" >> "$tfile"
            TEARDOWN_RC=1
        fi
        return "$TEARDOWN_RC"
    }
    fail() {
        echo "FAIL $*" >&2
        exit 1
    }
    finish_inner() {
        local rc=$?
        trap - EXIT INT TERM
        teardown
        if [ "$rc" -eq 0 ] && [ "$TEARDOWN_RC" -ne 0 ]; then
            rc=1
        fi
        exit "$rc"
    }
    trap finish_inner EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
    # The private session daemon is harness infrastructure (a sibling of this
    # script, not a workload process) and is stopped by dbus-run-session.
    PACE_BUS_DAEMON_PID=$(bus_owner_pid org.freedesktop.DBus 2>/dev/null || true)

    cp -r "$stage/share/plasma" "$XDG_DATA_HOME"/
    PKG_DIR="$XDG_DATA_HOME/plasma/wallpapers/org.nachotek.galactic-chaos"
    [ -f "$PKG_DIR/contents/ui/imports/galacticchaos/qmldir" ] || fail "installed package missing bundled module"

    # --- Nested compositor + authoritative output geometry -----------------
    start_group --timeout 900 kwin kwin_wayland --virtual --socket "$WAYLAND_DISPLAY" \
        --no-lockscreen --no-global-shortcuts --no-kactivities \
        --width 1920 --height 1080 --output-count "$outputs"
    ready=0
    for _ in $(seq 1 100); do
        [ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ] && { ready=1; break; }
        sleep 0.2
    done
    [ "$ready" = 1 ] || fail "nested kwin_wayland did not start"
    timeout 60s "$QMLTESTRUNNER" -input "$REPO/runtime/output-probe.qml" \
        -platform wayland > "$run_dir/output-probe.log" 2>&1 || fail "output probe failed"
    grep -o 'PROBE screen=.*' "$run_dir/output-probe.log" > "$run_dir/outputs.txt"
    actual=$(wc -l < "$run_dir/outputs.txt" | tr -d ' ')
    [ "$actual" = "$outputs" ] || fail "output probe saw $actual outputs, expected $outputs"
    awk '/PROBE screen=/ {
        name=""; w=""; h=""; dpr=""; x=""; y="";
        for (i = 1; i <= NF; i++) {
            split($i, kv, "=");
            if (kv[1] == "screen") name = kv[2];
            else if (kv[1] == "logical") { split(kv[2], wh, "x"); w = wh[1]; h = wh[2]; }
            else if (kv[1] == "dpr") dpr = kv[2];
            else if (kv[1] == "origin") { split(kv[2], xy, ","); x = xy[1]; y = xy[2]; }
        }
        if (name != "" && w != "") print name, w, h, dpr, x, y;
    }' "$run_dir/outputs.txt" | sort -k5,5n -k1,1 > "$run_dir/views.txt"
    if ! awk -v n="$outputs" '
        $2 != 1920 || $3 != 1080 || $4 != 1 || $6 != 0 { bad=1 }
        $5 != (NR - 1) * 1920 { bad=1 }
        END { exit (bad || NR != n) }' "$run_dir/views.txt"; then
        fail "output geometry is not ${outputs}x 1920x1080 DPR1 adjacent"
    fi
    awk 'BEGIN { printf "["; first = 1 }
    {
        if (!first) printf ",";
        first = 0;
        printf "{\"id\":\"%s\",\"x\":%s,\"y\":%s,\"width\":%s,\"height\":%s,\"dpr\":%s}", $1, $5, $6, $2, $3, $4;
    }
    END { printf "]\n" }' "$run_dir/views.txt" > "$run_dir/topology.json"
    TOPO="$run_dir/topology.json"

    # --- Real WorldService + real wallpaper shell --------------------------
    start_group service "$stage/bin/galactic-chaos-worldservice" \
        --topology "$TOPO" --seed "$seed" --speed 1 --scene survey --density "$density"
    service_group=$LAST_PID
    owned=0
    for _ in $(seq 1 100); do
        [ -n "$(bus_owner_pid org.nachotek.GalacticChaos.WorldService)" ] && { owned=1; break; }
        sleep 0.1
    done
    [ "$owned" = 1 ] || fail "WorldService did not acquire its bus name"
    SVC_PID=$(bus_owner_pid org.nachotek.GalacticChaos.WorldService)
    [ -n "$SVC_PID" ] || fail "WorldService owner pid unknown"

    shell_eval() {
        gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell \
            --method org.kde.PlasmaShell.evaluateScript "$1" 2>&1 \
            | sed -n "s/^('\\(.*\\)',)$/\\1/p"
    }
    start_plasma() {
        local log="$1"
        start_group --timeout 900 "$log" plasmashell --no-respawn
        PLASMA_PID=$LAST_PID
        for _ in $(seq 1 120); do
            gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell \
                --method org.kde.PlasmaShell.evaluateScript 'print("ok")' >/dev/null 2>&1 && return 0
            sleep 0.2
        done
        return 1
    }
    stop_plasma() {
        stop_group "${PLASMA_PID:-}"
        PLASMA_PID=""
    }
    select_wallpaper() {
        shell_eval 'desktops().forEach(function(d){ d.wallpaperPlugin = "org.nachotek.galactic-chaos" }); print("selected")' >/dev/null 2>&1
        for _ in $(seq 1 100); do
            case "$(gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell --method org.kde.PlasmaShell.wallpaper 0 2>/dev/null)" in
                *org.nachotek.galactic-chaos*) return 0 ;;
            esac
            sleep 0.25
        done
        return 1
    }
    svc_prop() {
        gdbus call --session --dest org.nachotek.GalacticChaos.WorldService \
            --object-path /org/nachotek/GalacticChaos/World \
            --method org.freedesktop.DBus.Properties.Get \
            org.nachotek.GalacticChaos.World1 "$1" 2>/dev/null \
            | sed -n 's/.*<\(.*\)>.*/\1/p' | awk '{print $NF}'
    }

    start_plasma plasmashell || fail "nested plasmashell did not start"
    desk=0
    for _ in $(seq 1 80); do
        desk=$(shell_eval 'print(desktops().length)' 2>/dev/null)
        [ "${desk:-0}" -ge "$outputs" ] 2>/dev/null && break
        sleep 0.25
    done
    [ "${desk:-0}" -ge "$outputs" ] || fail "plasmashell created fewer desktops than outputs"
    select_wallpaper || fail "wallpaper selection failed"
    matched=0
    for _ in $(seq 1 100); do
        matched=$(grep -c "TOPOLOGY root screen=.* matched" "$run_dir/plasmashell.log" 2>/dev/null || true)
        [ "${matched:-0}" -ge "$outputs" ] && break
        sleep 0.25
    done
    [ "${matched:-0}" -ge "$outputs" ] || fail "wallpaper roots did not match authoritative outputs"

    # Persist Speed=4 and restart the shell: normal startup path applies 4x.
    shell_eval 'desktops().forEach(function(d){ d.currentConfigGroup = ["Wallpaper", "org.nachotek.galactic-chaos", "General"]; d.writeConfig("Speed", 4); }); print("wrote-speed")' > "$run_dir/write-config.log" 2>&1
    sleep 0.5
    stop_plasma
    sleep 1
    start_plasma plasmashell-restart || fail "nested plasmashell did not restart"
    select_wallpaper || fail "wallpaper selection after restart failed"
    speed_before=""
    for _ in $(seq 1 100); do
        speed_before=$(svc_prop speed)
        awk -v s="${speed_before:-0}" 'BEGIN { exit !(s > 3.5 && s < 4.5) }' && break
        sleep 0.1
    done
    awk -v s="${speed_before:-0}" 'BEGIN { exit !(s > 3.5 && s < 4.5) }' \
        || fail "service did not reach persisted 4x (got ${speed_before:-none})"
    grep -q "TOPOLOGY startup speed=4 applied" "$run_dir/plasmashell-restart.log" \
        || fail "no containment applied persisted 4x startup speed"
    printf 'startup_speed=%s\n' "$speed_before" > "$run_dir/startup-speed.txt"

    # Warm up at 4x.
    sleep "$warmup"

    # --- Monitor + equal measurement windows ------------------------------
    setsid python3 "$REPO/runtime/plasma-pace-monitor.py" \
        --output "$run_dir/monitor.jsonl" --pid "$SVC_PID" --interval 0.1 \
        > "$run_dir/monitor.log" 2>&1 &
    MON_PID=$!
    ready=0
    for _ in $(seq 1 50); do
        [ -s "$run_dir/monitor.jsonl" ] && { ready=1; break; }
        sleep 0.1
    done
    [ "$ready" = 1 ] || fail "progress monitor did not start"
    sleep 0.4

    printf 'label\tspeed\tstart_mono_ns\tend_mono_ns\tstart_wall_ms\tend_wall_ms\n' > "$run_dir/windows.tsv"
    stamp() {
        python3 -c 'import time; print(time.clock_gettime_ns(time.CLOCK_MONOTONIC), time.time_ns() // 1000000)'
    }
    record_window() {
        local label="$1" speed="$2" s_mono s_wall e_mono e_wall
        read -r s_mono s_wall < <(stamp)
        sleep "$window_seconds"
        read -r e_mono e_wall < <(stamp)
        printf '%s\t%s\t%s\t%s\t%s\t%s\n' \
            "$label" "$speed" "$s_mono" "$e_mono" "$s_wall" "$e_wall" >> "$run_dir/windows.tsv"
    }
    bracket_timeout=12
    wait_for_speed_commit() { # <log> <speed> <fresh|after> <since_ns> [timeout_s]
        python3 - "$@" <<'PY'
import sys, time
from pathlib import Path
path = Path(sys.argv[1])
speed = float(sys.argv[2])
mode = sys.argv[3]
since = int(sys.argv[4])
timeout = float(sys.argv[5]) if len(sys.argv) > 5 else 12.0
prefix = "galacticchaos.pacing.publication: "
deadline = time.monotonic() + timeout
while True:
    if path.exists():
        try:
            lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        except OSError:
            lines = []
        for raw in lines:
            if not raw.startswith(prefix):
                continue
            parts = raw[len(prefix):].split()
            if len(parts) != 6:
                continue
            try:
                mono = int(parts[0])
                row_speed = float(parts[5])
            except ValueError:
                continue
            if abs(row_speed - speed) > 0.05:
                continue
            if (mode == "after" and mono > since) or (
                mode == "fresh" and mono >= since
            ):
                print(mono)
                raise SystemExit(0)
    if time.monotonic() >= deadline:
        print(
            f"timed out waiting for {speed:g}x publication commit "
            f"({mode}) at {since} ns",
            file=sys.stderr,
        )
        raise SystemExit(1)
    time.sleep(0.05)
PY
    }
    pace_publication_ok=1
    read -r bracket_start_ns _ < <(stamp)
    if wait_for_speed_commit "$run_dir/service.log" 4 fresh \
            "$bracket_start_ns" "$bracket_timeout"; then
        for i in $(seq 1 "$window_count"); do
            record_window "4x-w$i" 4
        done
        read -r bracket_end_ns _ < <(stamp)
        if ! wait_for_speed_commit "$run_dir/service.log" 4 after \
                "$bracket_end_ns" "$bracket_timeout"; then
            echo "FAIL pace 4x publication tail bracket missing after windows (bounded readiness)" >&2
            pace_publication_ok=0
        fi
    else
        echo "FAIL pace 4x publication bracket missing before windows (bounded readiness)" >&2
        pace_publication_ok=0
    fi

    mkdir -p "$run_dir/probes"
    ln -sfn "$PKG_DIR" "$run_dir/package"
    cp "$REPO/runtime/settings-probe.qml" "$run_dir/probes/"
    timeout 60s "$QMLTESTRUNNER" -input "$run_dir/probes/settings-probe.qml" \
        -platform wayland > "$run_dir/settings-probe.log" 2>&1 \
        || fail "real settings page probe failed (see settings-probe.log)"
    grep -q '^Totals: .*0 failed' "$run_dir/settings-probe.log" \
        || fail "real settings page probe reported failures"
    speed_after=""
    for _ in $(seq 1 100); do
        speed_after=$(svc_prop speed)
        awk -v s="${speed_after:-0}" 'BEGIN { exit !(s > 19.5 && s < 20.5) }' && break
        sleep 0.1
    done
    awk -v s="${speed_after:-0}" 'BEGIN { exit !(s > 19.5 && s < 20.5) }' \
        || fail "settings page did not reach 20x (got ${speed_after:-none})"
    printf 'speed_before=%s\nspeed_after=%s\n' "$speed_before" "$speed_after" > "$run_dir/speed-readback.txt"
    sleep "$settle"
    read -r bracket_start_ns _ < <(stamp)
    if wait_for_speed_commit "$run_dir/service.log" 20 fresh \
            "$bracket_start_ns" "$bracket_timeout"; then
        for i in $(seq 1 "$window_count"); do
            record_window "20x-w$i" 20
        done
        read -r bracket_end_ns _ < <(stamp)
        if ! wait_for_speed_commit "$run_dir/service.log" 20 after \
                "$bracket_end_ns" "$bracket_timeout"; then
            echo "FAIL pace 20x publication tail bracket missing after windows (bounded readiness)" >&2
            pace_publication_ok=0
        fi
    else
        echo "FAIL pace 20x publication bracket missing before windows (bounded readiness)" >&2
        pace_publication_ok=0
    fi
    # Let the monitor take a post-window sample so exact endpoints are bracketed.
    sleep 0.3

    kill -TERM "$MON_PID" 2>/dev/null || true
    for _ in $(seq 1 30); do
        kill -0 "$MON_PID" 2>/dev/null || break
        sleep 0.1
    done
    kill -KILL "$MON_PID" 2>/dev/null || true
    wait "$MON_PID" 2>/dev/null || true
    MON_PID=""

    if [ "$pace_publication_ok" = 1 ]; then
        echo "PASS startup/config/settings/measurement phases completed" > "$run_dir/phases.txt"
    else
        echo "FAIL pace publication brackets incomplete" > "$run_dir/phases.txt"
    fi
    stop_plasma
    stop_group "$service_group"
    teardown
    if [ "$pace_publication_ok" != 1 ]; then
        exit 1
    fi
    exit "$TEARDOWN_RC"
fi

# ---------------------------------------------------------------------------
# Outer orchestration: build once, run the requested matrix cases.
# ---------------------------------------------------------------------------
DO_BUILD=1
WINDOW_SECONDS=12
WINDOWS=2
WINDOW_OPTION_OVERRIDE=0
WARMUP=2
SETTLE=0
SEED=24301
CASES="baseline-1,baseline-2,dense-1,dense-2"
EVIDENCE=""
while [ $# -gt 0 ]; do
    case "$1" in
        --no-build) DO_BUILD=0; shift ;;
        --window-seconds) WINDOW_SECONDS="$2"; WINDOW_OPTION_OVERRIDE=1; shift 2 ;;
        --windows) WINDOWS="$2"; WINDOW_OPTION_OVERRIDE=1; shift 2 ;;
        --warmup) WARMUP="$2"; shift 2 ;;
        --settle) SETTLE="$2"; shift 2 ;;
        --seed) SEED="$2"; shift 2 ;;
        --cases) CASES="$2"; shift 2 ;;
        --evidence) EVIDENCE="$2"; shift 2 ;;
        -h|--help) sed -n '2,30p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

validate_number() { # validate_number <name> <value> <positive|nonnegative>
    python3 - "$1" "$2" "$3" <<'PY' || exit 2
import math, sys
name, text, kind = sys.argv[1], sys.argv[2], sys.argv[3]
try:
    value = float(text)
except ValueError:
    print(f"FAIL {name} is not a number: {text!r}", file=sys.stderr)
    raise SystemExit(2)
if not math.isfinite(value) or (value <= 0 if kind == "positive" else value < 0):
    print(f"FAIL {name} must be finite and {kind}: {text!r}", file=sys.stderr)
    raise SystemExit(2)
PY
}
validate_integer() { # validate_integer <name> <value>
    case "$2" in
        ''|*[!0-9]*) echo "FAIL $1 must be a positive integer: '$2'" >&2; exit 2 ;;
    esac
    [ "$2" -gt 0 ] || { echo "FAIL $1 must be positive: '$2'" >&2; exit 2; }
}

validate_number window-seconds "$WINDOW_SECONDS" positive
validate_integer windows "$WINDOWS"
[ "$WINDOWS" -ge 2 ] || { echo "FAIL at least two windows per speed are required" >&2; exit 2; }
validate_number warmup "$WARMUP" nonnegative
validate_number settle "$SETTLE" nonnegative
validate_integer seed "$SEED"

# Reject empty, empty-element, duplicate or unrecognised case inventories
# before creating any evidence or session.
compact_cases=$(printf '%s' "$CASES" | tr -d '[:space:]')
if [ -z "$compact_cases" ]; then
    echo "FAIL case inventory is empty" >&2
    exit 2
fi
case "$compact_cases" in
    ,*|*,|*,,*) echo "FAIL case inventory contains an empty entry: '$CASES'" >&2; exit 2 ;;
esac
IFS=',' read -r -a raw_cases <<< "$compact_cases"
case_array=()
declare -A seen_cases=()
for case_name in "${raw_cases[@]}"; do
    if [ -z "$case_name" ]; then
        echo "FAIL case inventory contains an empty entry: '$CASES'" >&2
        exit 2
    fi
    case "$case_name" in
        baseline-1|baseline-2|dense-1|dense-2) ;;
        *) echo "FAIL unrecognised case '$case_name' in inventory '$CASES'" >&2; exit 2 ;;
    esac
    if [ -n "${seen_cases[$case_name]:-}" ]; then
        echo "FAIL duplicate case '$case_name' in inventory '$CASES'" >&2
        exit 2
    fi
    seen_cases[$case_name]=1
    case_array+=("$case_name")
done
[ "${#case_array[@]}" -gt 0 ] || { echo "FAIL case inventory is empty" >&2; exit 2; }

REPO_CANON=$(realpath -m -- "$REPO")
if [ -n "$EVIDENCE" ]; then
    EV_CANON=$(realpath -m -- "$EVIDENCE") || { echo "FAIL cannot resolve evidence path: $EVIDENCE" >&2; exit 2; }
    HOME_CANON=$(realpath -m -- "$HOME")
    case "$EV_CANON" in
        /|"$HOME_CANON"|"$REPO_CANON")
            echo "FAIL refusing unsafe evidence directory: $EVIDENCE" >&2; exit 2 ;;
    esac
    case "$EV_CANON" in
        "$REPO_CANON"/*)
            case "$EV_CANON" in
                "$REPO_CANON/runtime/evidence/"*|"$REPO_CANON/.verification/"*) ;;
                *) echo "FAIL refusing evidence directory inside source tree outside runtime/evidence or .verification: $EVIDENCE" >&2; exit 2 ;;
            esac ;;
    esac
    if [ -e "$EV_CANON" ]; then
        [ -d "$EV_CANON" ] || { echo "FAIL evidence path is not a directory: $EVIDENCE" >&2; exit 2; }
        if [ -n "$(ls -A -- "$EV_CANON" 2>/dev/null)" ]; then
            echo "FAIL refusing to reuse non-empty evidence directory (no deletion): $EVIDENCE" >&2
            exit 2
        fi
    else
        mkdir -p -- "$EV_CANON" || { echo "FAIL cannot create evidence directory: $EVIDENCE" >&2; exit 2; }
    fi
    EV="$EV_CANON"
else
    mkdir -p "$REPO/runtime/evidence" || exit 1
    EV=$(mktemp -d "$REPO/runtime/evidence/pace-$(date -u +%Y%m%dT%H%M%SZ)-XXXXXX") || exit 1
fi
COMMIT=$(git -C "$REPO" rev-parse HEAD 2>/dev/null || echo unknown)
BRANCH=$(git -C "$REPO" rev-parse --abbrev-ref HEAD 2>/dev/null || echo unknown)
if [ "$WINDOW_OPTION_OVERRIDE" = 1 ]; then
    DIAGNOSTIC=true
    echo "NOTE diagnostic window override: window_seconds=$WINDOW_SECONDS windows=$WINDOWS (same official analyzer criteria apply; defaults are 12s x 2)" >&2
else
    DIAGNOSTIC=false
fi
probe_root=$(mktemp -d "${TMPDIR:-/tmp}/gc-pace-host-XXXXXX") || exit 1
{
    echo "commit=$COMMIT"
    echo "branch=$BRANCH"
    echo "started_utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "host=$(uname -sr)"
    echo "cpu=$(lscpu | sed -n 's/^Model name:[[:space:]]*//p' | head -1)"
    echo "cores=$(nproc)"
    echo "kwin=$(gc_run_host_probe "$probe_root" kwin_wayland --version 2>/dev/null | head -1)"
    echo "plasmashell=$(gc_run_host_probe "$probe_root" plasmashell --version 2>/dev/null | head -1)"
    echo "qt=$(gc_run_host_probe "$probe_root" qmake6 -query QT_VERSION 2>/dev/null || echo unknown)"
    echo "monotonic_clock=CLOCK_MONOTONIC"
    echo "seed=$SEED window_seconds=$WINDOW_SECONDS windows=$WINDOWS warmup=$WARMUP settle=$SETTLE diagnostic=$DIAGNOSTIC"
} > "$EV/host.txt"
rm -rf -- "$probe_root" 2>/dev/null || true
echo "evidence: $EV"

if [ "$DO_BUILD" = 1 ]; then
    if ! cmake -S "$REPO" -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
            -DCMAKE_INSTALL_PREFIX="$STAGE" \
            -DKDE_INSTALL_QMLDIR=lib/qml \
            -DKDE_INSTALL_DATADIR=share \
            -DKDE_INSTALL_BINDIR=bin > "$EV/configure.log" 2>&1 \
        || ! cmake --build "$BUILD" -j"$(nproc)" > "$EV/build.log" 2>&1 \
        || ! cmake --install "$BUILD" > "$EV/install.log" 2>&1; then
        echo "FAIL build/stage failed (see $EV)" >&2
        exit 1
    fi
fi
[ -x "$STAGE/bin/galactic-chaos-worldservice" ] || { echo "FAIL staged service missing" >&2; exit 1; }

matrix_ok=1
aborted=0
summary="$EV/matrix.tsv"
printf 'case\tworkload\toutputs\tdensity\tstatus\tteardown\tpace_ratio\tactual_4x\tpublished_4x\tcpu_4x\tactual_20x\tpublished_20x\tcpu_20x\tpub_hz_4x\tpub_hz_20x\tsim_cores_4x\tsim_cores_20x\tstep_cpu_us_4x\tstep_cpu_us_20x\tcapacity_4x\tcapacity_20x\tdiscarded_sim_s_4x\tdiscarded_sim_s_20x\n' > "$summary"
for case_name in "${case_array[@]}"; do
    case "$case_name" in
        baseline-1) workload=baseline; outputs=1 ;;
        baseline-2) workload=baseline; outputs=2 ;;
        dense-1)    workload=dense; outputs=1 ;;
        dense-2)    workload=dense; outputs=2 ;;
    esac
    if [ "$workload" = baseline ]; then density=0; else density=1200; fi
    run_dir="$EV/$case_name"
    if [ -e "$run_dir" ]; then
        echo "FAIL refusing to reuse existing case directory: $run_dir" >&2
        exit 2
    fi
    mkdir "$run_dir" || { echo "FAIL cannot create case directory: $run_dir" >&2; exit 2; }
    printf '{"case":"%s","workload":"%s","outputs":%s,"density":%s,"seed":%s,"window_seconds":%s,"windows":%s,"warmup":%s,"settle":%s,"diagnostic":%s,"monotonic_clock":"CLOCK_MONOTONIC","commit":"%s","branch":"%s"}\n' \
        "$case_name" "$workload" "$outputs" "$density" "$SEED" "$WINDOW_SECONDS" "$WINDOWS" "$WARMUP" "$SETTLE" "$DIAGNOSTIC" "$COMMIT" "$BRANCH" > "$run_dir/meta.json"
    root=$(mktemp -d "${TMPDIR:-/tmp}/gc-pace-XXXXXX") || exit 1
    if ! mkdir -p "$root/run" "$root/config" "$root/share" "$root/cache" "$root/home" "$root/state" ||
        ! chmod 700 "$root/run"; then
        rmdir "$root"/{run,config,share,cache,home,state} "$root" 2>/dev/null || true
        exit 1
    fi
    env -u DBUS_SESSION_BUS_ADDRESS -u DISPLAY -u WAYLAND_DISPLAY \
        XDG_RUNTIME_DIR="$root/run" XDG_CONFIG_HOME="$root/config" \
        XDG_DATA_HOME="$root/share" XDG_CACHE_HOME="$root/cache" \
        XDG_STATE_HOME="$root/state" HOME="$root/home" \
        XDG_CONFIG_DIRS=/etc/xdg XDG_DATA_DIRS=/usr/local/share:/usr/share \
        QT_NO_XDG_DESKTOP_PORTAL=1 QT_QPA_PLATFORM=offscreen \
        dbus-run-session -- env \
        GC_PACE_INNER=1 GC_PACE_ROOT="$root" GC_PACE_RUN_DIR="$run_dir" \
        GC_PACE_STAGE="$STAGE" GC_PACE_WORKLOAD="$workload" GC_PACE_DENSITY="$density" \
        GC_PACE_OUTPUTS="$outputs" GC_PACE_SEED="$SEED" \
        GC_PACE_WINDOW_SECONDS="$WINDOW_SECONDS" GC_PACE_WINDOWS="$WINDOWS" \
        GC_PACE_WARMUP="$WARMUP" GC_PACE_SETTLE="$SETTLE" \
        bash "$0" > "$run_dir/inner.log" 2>&1
    inner_rc=$?
    teardown_state=missing
    tfile="$run_dir/teardown.txt"
    if [ -s "$tfile" ]; then
        if grep -q '^FAIL teardown:' "$tfile" || grep -q '^RESULT: FAIL$' "$tfile"; then
            teardown_state=failed
        elif grep -q '^PASS teardown: no private processes remain$' "$tfile" \
            && grep -q '^PASS teardown: private Wayland socket released$' "$tfile" \
            && grep -q '^RESULT: PASS$' "$tfile"; then
            teardown_state=pass
        else
            teardown_state=incomplete
        fi
    fi
    cleanup_failed=0
    if [ "$teardown_state" = pass ]; then
        rm -rf "$root" 2>/dev/null || true
    else
        cleanup_failed=1
    fi
    analysis_rc=1
    if [ -s "$run_dir/monitor.jsonl" ] && [ -s "$run_dir/windows.tsv" ] \
        && [ -s "$run_dir/service.log" ]; then
        python3 "$REPO/runtime/analyze-plasma-pace.py" "$run_dir" \
            --json-out "$run_dir/analysis.json" \
            --text-out "$run_dir/analysis.txt" > "$run_dir/analysis.stdout" 2>&1
        analysis_rc=$?
    fi
    status=PASS
    if [ "$inner_rc" != 0 ] || [ "$analysis_rc" != 0 ] || [ "$teardown_state" != pass ]; then
        status=FAIL
        matrix_ok=0
    fi
    python3 - "$run_dir" "$status" "$teardown_state" "$summary" "$inner_rc" "$analysis_rc" <<'PY'
import json, sys
from pathlib import Path
run = Path(sys.argv[1]); status = sys.argv[2]; teardown_state = sys.argv[3]; summary = Path(sys.argv[4])
inner_rc = sys.argv[5]; analysis_rc = sys.argv[6]
meta = json.loads((run / "meta.json").read_text())
row = {
    "case": meta["case"], "workload": meta["workload"], "outputs": meta["outputs"],
    "density": meta["density"], "status": status, "teardown": teardown_state,
    "pace_ratio": "", "actual_4x": "", "published_4x": "", "cpu_4x": "",
    "actual_20x": "", "published_20x": "", "cpu_20x": "",
    "pub_hz_4x": "", "pub_hz_20x": "", "sim_cores_4x": "", "sim_cores_20x": "",
    "step_cpu_us_4x": "", "step_cpu_us_20x": "", "capacity_4x": "", "capacity_20x": "",
    "discarded_sim_s_4x": "", "discarded_sim_s_20x": "",
}
ap = run / "analysis.json"
if ap.exists():
    try:
        a = json.loads(ap.read_text())
        s = a["summary_by_speed"]
        keys = sorted(s, key=float)
        if len(keys) >= 2:
            lo, hi = s[keys[0]], s[keys[-1]]
            row.update({
                "pace_ratio": a["pace_ratio_20x_over_4x"],
                "actual_4x": lo["actual_pace_mean"],
                "published_4x": lo["published_pace_mean"],
                "cpu_4x": lo["cpu_cores_mean"],
                "actual_20x": hi["actual_pace_mean"],
                "published_20x": hi["published_pace_mean"],
                "cpu_20x": hi["cpu_cores_mean"],
                "pub_hz_4x": lo["publication_hz_mean"],
                "pub_hz_20x": hi["publication_hz_mean"],
                "sim_cores_4x": lo["sim_thread_cores_mean"],
                "sim_cores_20x": hi["sim_thread_cores_mean"],
                "step_cpu_us_4x": lo["cpu_us_per_step_aggregate"],
                "step_cpu_us_20x": hi["cpu_us_per_step_aggregate"],
                "capacity_4x": lo["capacity_pace_aggregate"],
                "capacity_20x": hi["capacity_pace_aggregate"],
                "discarded_sim_s_4x": lo["discarded_sim_s_total"],
                "discarded_sim_s_20x": hi["discarded_sim_s_total"],
            })
    except Exception as exc:
        row["status"] = f"FAIL({exc})"
columns = [
    "case", "workload", "outputs", "density", "status", "teardown", "pace_ratio",
    "actual_4x", "published_4x", "cpu_4x", "actual_20x", "published_20x",
    "cpu_20x", "pub_hz_4x", "pub_hz_20x", "sim_cores_4x", "sim_cores_20x",
    "step_cpu_us_4x", "step_cpu_us_20x", "capacity_4x", "capacity_20x",
    "discarded_sim_s_4x", "discarded_sim_s_20x",
]
with summary.open("a") as handle:
    handle.write("\t".join(str(row[k]) for k in columns) + "\n")
print(f"{status}  {meta['case']}: inner_rc={inner_rc} analysis_rc={analysis_rc} "
      f"teardown={teardown_state} ratio={row['pace_ratio']} "
      f"actual 4x={row['actual_4x']} 20x={row['actual_20x']} "
      f"sim_cores 4x={row['sim_cores_4x']} 20x={row['sim_cores_20x']} "
      f"capacity 20x={row['capacity_20x']}")
PY
    if [ "$status" = FAIL ]; then
        echo "  inner_rc=$inner_rc analysis_rc=$analysis_rc teardown=$teardown_state"
        case "$teardown_state" in
            missing)
                echo "  FAIL teardown proof missing: $tfile was not written" ;;
            incomplete)
                echo "  FAIL teardown proof incomplete: $tfile" ;;
            failed)
                echo "  FAIL teardown failed: $tfile" ;;
        esac
        if [ -f "$tfile" ]; then sed -n '1,20p' "$tfile"; fi
        if [ -f "$run_dir/analysis.txt" ]; then tail -20 "$run_dir/analysis.txt"; fi
        tail -20 "$run_dir/inner.log" 2>/dev/null || true
    fi
    if [ "$cleanup_failed" = 1 ]; then
        echo "ABORT: cleanup/teardown proof failed for $case_name (teardown=$teardown_state); not running further cases" >&2
        echo "  private root preserved: $root" >&2
        aborted=1
        break
    fi
done

if [ "$matrix_ok" = 1 ] && [ "$aborted" = 0 ]; then
    echo "RESULT: PASS all cases" | tee "$EV/summary.txt"
    exit 0
fi
if [ "$aborted" = 1 ]; then
    echo "RESULT: FAIL (aborted after cleanup failure)" | tee "$EV/summary.txt"
else
    echo "RESULT: FAIL" | tee "$EV/summary.txt"
fi
exit 1
