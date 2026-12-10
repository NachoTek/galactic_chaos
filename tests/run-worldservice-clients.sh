#!/usr/bin/env bash
# Client proof against the real simulation-backed WorldService (Ticket #20).
# All calls run on the disposable session bus supplied by CTest.
set -euo pipefail
WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/wsclients.XXXXXX")"
trap 'kill "$svc" 2>/dev/null || true; wait "$svc" 2>/dev/null || true; rm -rf "$WORKDIR"' EXIT
ulimit -c 0
# The service now defers topology to the first client; these protocol proofs do
# not publish topology, so they explicitly opt in to the built-in fixture.
"$WORLDSERVICE" --default-topology & svc=$!
# Wait for the service to own its bus name (fixed sleep races on slow runs).
ready=0
for i in $(seq 1 60); do
 if "$CLIENT" read > "$WORKDIR/client-a" 2>/dev/null; then ready=1; break; fi
 sleep .1
done
test "$ready" = 1 || { echo "WorldService never appeared on the bus" >&2; exit 1; }
# Ids are stable across snapshots while the simulation steps.
"$CLIENT" stable > "$WORKDIR/client-stable"
# QueryDelta catch-up from the cursor and gap/fallback signalling.
"$CLIENT" delta > "$WORKDIR/client-delta"
# Real simulated motion: tick advances and objects move under the fixed seed.
"$CLIENT" motion > "$WORKDIR/client-motion"
cat "$WORKDIR/client-a" "$WORKDIR/client-stable" "$WORKDIR/client-delta" "$WORKDIR/client-motion"
