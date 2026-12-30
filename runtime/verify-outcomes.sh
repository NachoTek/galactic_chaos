#!/usr/bin/env bash
# Run from the repository root. Each lane can be selected independently.
set -euo pipefail

harness=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)

sandbox=$(mktemp -d /tmp/gc-verify.XXXXXX)
cleanup() {
    # A portal mount can disappear shortly after the private bus exits.
    for attempt in 1 2 3; do
        if rm -rf -- "$sandbox" 2>/dev/null; then
            return
        fi
        sleep 0.2
    done
    rm -rf -- "$sandbox"
}
trap cleanup EXIT
export HOME="$sandbox"
export XDG_RUNTIME_DIR="$sandbox/run"
export XDG_DATA_HOME="$sandbox/data"
export XDG_CONFIG_HOME="$sandbox/config"
export XDG_STATE_HOME="$sandbox/state"
export XDG_CACHE_HOME="$sandbox/cache"
export XDG_CONFIG_DIRS=/etc/xdg
export DBUS_SESSION_BUS_ADDRESS=disabled:
mkdir -m 700 -p "$XDG_RUNTIME_DIR" "$XDG_DATA_HOME" "$XDG_CONFIG_HOME" \
    "$XDG_STATE_HOME" "$XDG_CACHE_HOME"
unset DISPLAY WAYLAND_DISPLAY QML_IMPORT_PATH QML2_IMPORT_PATH
unset GALACTIC_CHAOS_TOPOLOGY GALACTIC_CHAOS_TOPOLOGY_JSON GALACTIC_CHAOS_SPEED GALACTIC_CHAOS_SEED
export QT_QPA_PLATFORM=offscreen
export QT_NO_XDG_DESKTOP_PORTAL=1

lane=${1:-}
if [[ "$lane" == nested ]]; then
    export XDG_DATA_DIRS=/usr/local/share:/usr/share
    mkdir -p .verification
    transcript=$(mktemp "$PWD/.verification/nested-XXXXXX.log")
    # Bus-activated desktop helpers can outlive the compositor and inherit its
    # stdout/stderr. Keep them in a private group and off the audit pipe.
    outputs=${2:-2}
    if (( $# >= 2 )); then shift 2; else shift; fi
    GC_VERIFICATION_SOURCE_ROOT="$PWD" setsid --wait bash "$harness/nested-plasma-check.sh" \
        --outputs "$outputs" --width 1920 --height 1080 "$@" >"$transcript" 2>&1 &
    session_pid=$!
    result=0
    wait "$session_pid" || result=$?
    if kill -TERM -- "-$session_pid" 2>/dev/null; then
        sleep 0.3
        kill -KILL -- "-$session_pid" 2>/dev/null || true
    fi
    printf 'Nested Plasma transcript: %s\n' "$transcript"
    cat "$transcript"
    exit "$result"
fi

case "$lane" in
    native|visual|viewer|cli|seed-roundtrip) ;;
    *) echo 'Usage: bash runtime/verify-outcomes.sh {native|visual|viewer|cli|seed-roundtrip|nested}' >&2
       exit 2 ;;
esac

# The explicit activation tests provide their own service files. The remaining
# tests must never activate a copy already installed on this machine.
export XDG_DATA_DIRS="$XDG_DATA_HOME"
build="$PWD/.verification/build"
mkdir -p "$build"
log=$(mktemp "$PWD/.verification/build-XXXXXX.log")
if ! { cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=RelWithDebInfo &&
        cmake --build "$build" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"; } >"$log" 2>&1; then
    tail -60 "$log" >&2
    exit 1
fi
printf 'Build transcript: %s\n' "$log"

case "$lane" in
    native)
        ctest --test-dir "$build" --output-on-failure --no-tests=error --timeout 300
        ;;
    visual)
        ctest --test-dir "$build" --output-on-failure --no-tests=error --timeout 120 \
            -R '^(installed-visual-smoke|render-(backgroundlayer|composition|composedrenderer|worldview(-pixels)?|nebula-texture|nebula-procedural)|worldservice-(dense-frame-parity|seam))$'
        ;;
    viewer)
        xvfb-run -a -s '-screen 0 1600x1000x24' env QT_QPA_PLATFORM=xcb \
            python3 "$harness/verify-viewer.py" "$build/galactic-chaos-viewer" viewer
        ;;
    cli|seed-roundtrip)
        python3 "$harness/verify-viewer.py" "$build/galactic-chaos-viewer" "$lane"
        ;;
esac
