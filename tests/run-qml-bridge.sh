#!/usr/bin/env bash
# Runs the QML bridge integration test against the real WorldService binary on
# a disposable session bus. Invoked by CTest inside dbus-run-session.
set -euo pipefail

: "${WORLDSERVICE:?WORLDSERVICE must point at the built service binary}"
: "${QMLTESTRUNNER:?QMLTESTRUNNER must point at qmltestrunner}"
: "${TESTFILE:?TESTFILE must point at the QML test}"
: "${QML_IMPORT_PATH:?QML_IMPORT_PATH must point at the build-tree QML module}"

ulimit -c 0

"$WORLDSERVICE" --default-topology &
svc=$!
cleanup() {
    kill "$svc" 2>/dev/null || true
    wait "$svc" 2>/dev/null || true
}
trap cleanup EXIT

# Wait until the service owns its well-known name. gdbus is part of the same
# run-time environment; a fixed sleep races on slow machines.
ready=0
for _ in $(seq 1 50); do
    if gdbus call --session \
        --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus \
        --method org.freedesktop.DBus.NameHasOwner \
        org.nachotek.GalacticChaos.WorldService 2>/dev/null | grep -q true; then
        ready=1
        break
    fi
    sleep 0.1
done
if [ "$ready" != 1 ]; then
    echo "WorldService never appeared on the session bus" >&2
    exit 1
fi

"$QMLTESTRUNNER" -input "$TESTFILE" -platform offscreen
