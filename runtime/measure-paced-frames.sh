#!/usr/bin/env bash
# runtime/measure-paced-frames.sh — #16 composed-renderer frame pacing.
#
# Measures the SHIPPED composition (package/contents/ui/components/
# ComposedRenderer.qml) on a disposable nested Wayland compositor. Timing is
# QQuickWindow::frameSwapped (presented frames), collected by
# runtime/frameprobe.cpp — not QML animation callbacks.
#
# Configurations:
#   - one 1280x800 output
#   - two 1280x800 outputs (two views in one process, one per output)
#   - one 2560x1600 logical output
# Each with:
#   - the real captured 69-star scene (runtime/fixtures/scene-69.json)
#   - a forced-load variant (4x the object list, quality pinned at 0)
# The one-output configuration also runs the 4x variant with auto quality to
# show the FrameMeter fallback engaging.
#
# Warm-up: 3 s discarded. Window: 30 s per run. Runs drive one full composition
# repaint per rendered frame (ComposedRenderer.driveFrames), i.e. a continuously
# painting wallpaper, so the numbers are a worst case, not the 30 Hz shipping
# publish cadence.
#
# Safety: identical lane rules to runtime/nested-plasma-check.sh. A private
# DBus session (dbus-run-session), private XDG_RUNTIME_DIR (0700), config,
# data, cache and HOME under mktemp -d, a nested `kwin_wayland --virtual` on a
# private socket, every child in its own setsid process group wrapped in
# timeout, torn down by group only. No plasmashell --replace, no live session
# or real ~/.config writes, no system install.
#
# Usage:
#   runtime/measure-paced-frames.sh [--warmup S] [--duration S] [--no-build]
#                                   [--only 1x1280x800|2x1280x800|1x2560x1600]
#
# Exit status 0 when every run produced a result.
set -uo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=runtime/private-session.sh
source "$REPO/runtime/private-session.sh"

if [ -z "${GC_PERF_INNER:-}" ]; then
    if ! NEST=$(mktemp -d "${TMPDIR:-/tmp}/gc-perf-XXXXXX"); then
        echo "measure-paced-frames.sh: could not create private root" >&2
        exit 1
    fi
    if [[ -z $NEST || $NEST == / || $NEST != /* ]]; then
        echo "measure-paced-frames.sh: invalid private root: '$NEST'" >&2
        exit 1
    fi
    if ! gc_prepare_private_dirs "$NEST" "$NEST/run" "$NEST/config" \
            "$NEST/share" "$NEST/cache" "$NEST/state" "$NEST/home"; then
        rm -rf -- "$NEST" 2>/dev/null || true
        echo "measure-paced-frames.sh: could not prepare private directories" >&2
        exit 1
    fi
    PERF_ACTIVE_PID=""

    cleanup_perf_outer() {
        local rc=$?
        trap - EXIT INT TERM
        local active_pid="${PERF_ACTIVE_PID:-}"
        local remove_failed=0
        if ! gc_remove_private_root "$NEST/run" "$NEST" /dev/null 3; then
            remove_failed=1
            echo "teardown failed; private root preserved: $NEST" >&2
            [[ $rc -eq 0 ]] && rc=1
        fi
        if [[ -n $active_pid ]]; then
            if (( remove_failed )); then
                kill -TERM -- "-$active_pid" 2>/dev/null || true
                sleep 0.2
                kill -KILL -- "-$active_pid" 2>/dev/null || true
            fi
            wait "$active_pid" 2>/dev/null || true
            PERF_ACTIVE_PID=""
        fi
        exit "$rc"
    }
    trap cleanup_perf_outer EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM

    status=0
    setsid --wait env \
        -u DBUS_SESSION_BUS_ADDRESS -u DBUS_STARTER_ADDRESS -u DBUS_STARTER_BUS_TYPE \
        -u DISPLAY -u WAYLAND_DISPLAY \
        -u QML_IMPORT_PATH -u QML2_IMPORT_PATH -u QT_QUICK_BACKEND \
        HOME="$NEST/home" \
        XDG_RUNTIME_DIR="$NEST/run" \
        XDG_CONFIG_HOME="$NEST/config" \
        XDG_DATA_HOME="$NEST/share" \
        XDG_CACHE_HOME="$NEST/cache" \
        XDG_STATE_HOME="$NEST/state" \
        XDG_CONFIG_DIRS=/etc/xdg XDG_DATA_DIRS=/usr/local/share:/usr/share \
        GC_PERF_INNER=1 GC_PERF_ROOT="$NEST" \
        dbus-run-session -- env GC_PERF_INNER=1 GC_PERF_ROOT="$NEST" \
        bash "${BASH_SOURCE[0]}" "$@" &
    PERF_ACTIVE_PID=$!
    wait "$PERF_ACTIVE_PID" || status=$?
    exit "$status"
fi

WARMUP=3
DURATION=30
DO_BUILD=1
ONLY=""
while [ $# -gt 0 ]; do
    case "$1" in
        --warmup)   WARMUP="$2"; shift 2 ;;
        --duration) DURATION="$2"; shift 2 ;;
        --no-build) DO_BUILD=0; shift ;;
        --only)     ONLY="$2"; shift 2 ;;
        -h|--help)  sed -n '2,45p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH"
BUILD="$REPO/runtime/measure-build"
PROBE="$BUILD/galactic-chaos-frame-probe"
FIXTURE="$REPO/runtime/fixtures/scene-69.json"
QML="$REPO/package/contents/ui/components/ComposedRenderer.qml"
CAPTURE_W=3840
CAPTURE_H=1080
EV="$REPO/runtime/evidence/perf-$(date -u +%Y%m%dT%H%M%SZ)"
if ! mkdir -p -- "$EV"; then
    echo "measure-paced-frames.sh: cannot create evidence directory: $EV" >&2
    exit 1
fi

PASSED=()
FAILED=()
note() { printf '%s\n' "$*"; }
record() {
    if [ "$1" = PASS ]; then PASSED+=("$2"); note "PASS  $2"
    else FAILED+=("$2"); note "FAIL  $2"; fi
}

: "${GC_PERF_ROOT:?GC_PERF_ROOT missing from outer harness}"
NEST="$GC_PERF_ROOT"
if [[ -z $NEST || $NEST == / || $NEST != /* ]]; then
    echo "measure-paced-frames.sh: invalid private root: '$NEST'" >&2
    exit 1
fi
export XDG_RUNTIME_DIR="$NEST/run"
export XDG_CONFIG_HOME="$NEST/config"
export XDG_DATA_HOME="$NEST/share"
export XDG_CACHE_HOME="$NEST/cache"
export XDG_STATE_HOME="$NEST/state"
export HOME="$NEST/home"
if ! gc_prepare_private_dirs "$NEST" "$HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" \
        "$XDG_CACHE_HOME" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"; then
    echo "measure-paced-frames.sh: could not prepare private directories under $NEST" >&2
    exit 1
fi
unset DISPLAY DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE \
    QML_IMPORT_PATH QML2_IMPORT_PATH QT_QUICK_BACKEND \
    GALACTIC_CHAOS_CAPTURE GALACTIC_CHAOS_TOPOLOGY \
    GALACTIC_CHAOS_TOPOLOGY_JSON GALACTIC_CHAOS_SPEED \
    GALACTIC_CHAOS_SEED GALACTIC_CHAOS_WORLD_CONFIG
export XDG_CONFIG_DIRS=/etc/xdg XDG_DATA_DIRS=/usr/local/share:/usr/share
export WAYLAND_DISPLAY="gc-render-perf"
export QT_QPA_PLATFORM=wayland
export KDE_FULL_SESSION=true
export XDG_CURRENT_DESKTOP=KDE
export XDG_SESSION_TYPE=wayland
export QT_FORCE_STDERR_LOGGING=1
ulimit -c 0

NESTED_PIDS=()
LAST_PID=""
start_group() {
    local log="$1"; shift
    setsid "$@" > "$EV/$log.log" 2>&1 &
    LAST_PID=$!
    NESTED_PIDS+=("$LAST_PID")
}
stop_group() {
    local pid="${1:-}"
    [ -n "$pid" ] || return 0
    kill -TERM -- "-$pid" 2>/dev/null
    for _ in $(seq 1 40); do
        kill -0 -- "-$pid" 2>/dev/null || break
        sleep 0.1
    done
    kill -KILL -- "-$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
    return 0
}
cleanup() {
    local rc=$?
    trap - EXIT INT TERM
    local pid
    for pid in ${NESTED_PIDS[@]+"${NESTED_PIDS[@]}"}; do stop_group "$pid"; done
    sleep 0.3
    # The outer wrapper owns the private bus daemon and reaps every process in
    # this private runtime (including bus-activated helpers) before removing
    # the root. Reaping here could signal the session bus itself.
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

note "== Galactic Chaos composed frame-pacing measurement (#16) =="
note "evidence: $EV"
note "private root: $NEST"
note "warmup=${WARMUP}s duration=${DURATION}s fixture=$FIXTURE"

# ---------------------------------------------------------------------------
# Build the probe (never a system install; isolated build dir).
# ---------------------------------------------------------------------------
if [ "$DO_BUILD" = 1 ]; then
    if ! cmake -S "$REPO" -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
            -DKDE_INSTALL_QMLDIR=lib/qml -DKDE_INSTALL_DATADIR=share \
            -DKDE_INSTALL_BINDIR=bin > "$EV/configure.log" 2>&1; then
        record FAIL "cmake configure (see configure.log)"; exit 1
    fi
    if ! cmake --build "$BUILD" -j"$(nproc)" --target galactic-chaos-frame-probe \
            > "$EV/build.log" 2>&1; then
        record FAIL "cmake build of the frame probe (see build.log)"; exit 1
    fi
    record PASS "frame probe built in isolated $BUILD"
fi
[ -x "$PROBE" ] || { record FAIL "frame probe missing at $PROBE"; exit 1; }
[ -s "$FIXTURE" ] || { record FAIL "fixture missing at $FIXTURE"; exit 1; }

fixture_stars=$(python3 - "$FIXTURE" <<'PY'
import json, sys
data = json.load(open(sys.argv[1]))
print(sum(1 for o in data if o.get("kind") == "star"))
PY
)
if [ "$fixture_stars" = 69 ]; then
    record PASS "fixture is the real 69-star scene ($(python3 -c 'import json,sys;print(len(json.load(open(sys.argv[1]))))' "$FIXTURE") objects)"
else
    record FAIL "fixture has $fixture_stars stars, expected 69"
fi

# ---------------------------------------------------------------------------
# One configuration: start kwin, run the probes, stop kwin.
# ---------------------------------------------------------------------------
run_config() { # run_config <label> <width> <height> <outputs>
    local label="$1" width="$2" height="$3" outputs="$4"
    if [ -n "$ONLY" ] && [ "$ONLY" != "$label" ]; then
        return 0
    fi
    note ""
    note "== configuration $label (${width}x${height} x $outputs output(s)) =="

    export WAYLAND_DISPLAY="gc-render-perf-$outputs-$width"
    start_group "kwin-$label" timeout 900s kwin_wayland --virtual \
        --socket "$WAYLAND_DISPLAY" --no-lockscreen --no-global-shortcuts \
        --no-kactivities --width "$width" --height "$height" \
        --output-count "$outputs"
    local kwin_pid=$LAST_PID
    local ready=0
    for _ in $(seq 1 120); do
        [ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ] && { ready=1; break; }
        sleep 0.25
    done
    if [ "$ready" != 1 ]; then
        record FAIL "$label: nested kwin did not create its socket"
        stop_group "$kwin_pid"
        return 1
    fi

    local run
    for run in "baseline:0:1" "stress-q0:0:4" "stress-auto:auto:4"; do
        local name="${run%%:*}"
        local rest="${run#*:}"
        local quality="${rest%%:*}"
        local multiply="${rest##*:}"
        # The auto-quality run only for the single 1280x800 output.
        if [ "$name" = "stress-auto" ] && [ "$label" != "1x1280x800" ]; then
            continue
        fi
        local runlabel="$label-$name"
        local args=(--qml "$QML" --fixture "$FIXTURE"
                    --capture-width "$CAPTURE_W" --capture-height "$CAPTURE_H"
                    --outputs "$outputs" --multiply "$multiply"
                    --warmup "$WARMUP" --duration "$DURATION"
                    --label "$runlabel" --raw-dir "$EV/raw")
        if [ "$quality" = "auto" ]; then
            args+=(--auto)
        else
            args+=(--quality "$quality")
        fi

        note "  run $runlabel (multiply=$multiply quality=$quality)"
        timeout $((WARMUP + DURATION + 90))s "$PROBE" "${args[@]}" \
            > "$EV/$runlabel.log" 2>&1
        local rc=$?
        local line
        line=$(sed -n 's/^RESULT //p' "$EV/$runlabel.log" | tail -1)
        if [ "$rc" = 0 ] && [ -n "$line" ]; then
            printf '%s\n' "$line" >> "$EV/results.jsonl"
            record PASS "$runlabel: $(printf '%s' "$line" | python3 -c '
import json,sys
d=json.load(sys.stdin)
print("p50=%.2f p95=%.2f p99=%.2f max=%.2f >20ms=%d frames=%d q=%s" % (
  d["p50_ms"], d["p95_ms"], d["p99_ms"], d["max_ms"], d["over20ms"],
  d["frames"], d["active_quality"]))')"
        else
            record FAIL "$runlabel: probe exit $rc, no RESULT line (see $runlabel.log)"
        fi
    done

    stop_group "$kwin_pid"
    sleep 0.5
    return 0
}

run_config "1x1280x800" 1280 800 1
run_config "2x1280x800" 1280 800 2
run_config "1x2560x1600" 2560 1600 1

# ---------------------------------------------------------------------------
# Summary table.
# ---------------------------------------------------------------------------
note ""
note "== results (presented frame intervals, ms) =="
if [ -s "$EV/results.jsonl" ]; then
    python3 - "$EV/results.jsonl" <<'PY' | tee "$EV/summary.txt"
import json, sys
rows = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
hdr = "| run | scene | outputs | objects | p50 | p95 | p99 | max | >20ms | frames | quality |"
print(hdr)
print("|---|---|---|---|---|---|---|---|---|---|---|")
for d in rows:
    print("| %s | %s | %d | %d | %.2f | %.2f | %.2f | %.2f | %d | %d | %s |" % (
        d["label"], d["scene"], d["outputs"], d["objects"],
        d["p50_ms"], d["p95_ms"], d["p99_ms"], d["max_ms"], d["over20ms"],
        d["frames"], d["active_quality"]))
PY
else
    record FAIL "no results collected"
fi

note ""
note "== summary =="
note "passed: ${#PASSED[@]}  failed: ${#FAILED[@]}"
note "evidence kept in: $EV"
[ "${#FAILED[@]}" -eq 0 ] || exit 1
exit 0
