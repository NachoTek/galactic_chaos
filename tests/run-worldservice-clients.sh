#!/usr/bin/env bash
set -euo pipefail
WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/wsclients.XXXXXX")"
trap 'kill "$svc" 2>/dev/null || true; wait "$svc" 2>/dev/null || true; rm -rf "$WORKDIR"' EXIT
"$WORLDSERVICE" & svc=$!
# Wait for the service to own its bus name (fixed sleep races on slow runs).
ulimit -c 0
ready=0
for i in $(seq 1 50); do
 if "$CLIENT" read > "$WORKDIR/client-a" 2>/dev/null; then ready=1; break; fi
 sleep .1
done
test "$ready" = 1 || { echo "WorldService never appeared on the bus"; exit 1; }
"$CLIENT" fixture > "$WORKDIR/client-b"
test "$(awk '{print $2,$3}' "$WORKDIR/client-a")" = "$(awk '{print $2,$3}' "$WORKDIR/client-b")"
"$CLIENT" delta
