#!/usr/bin/env bash
# Client proof against the real simulation-backed WorldService (Ticket #20).
# All calls run on the disposable session bus supplied by CTest.
set -euo pipefail
WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/wsclients.XXXXXX")"
trap 'kill "$svc" 2>/dev/null || true; wait "$svc" 2>/dev/null || true; rm -rf "$WORKDIR"' EXIT
ulimit -c 0
# The service now defers topology to the first client; these protocol proofs do
# not publish topology, so they explicitly opt in to the built-in fixture.
# Exercise the native compatibility path with a replay window large enough
# for a client to decode its Snapshot. Activation tests cover default density.
# Horizon capture is off here so the protocol's snapshot-id stability check is
# not racing the dense scene's legitimate Star removals (#78).
"$WORLDSERVICE" --default-topology --density 64 --log-ticks 32 \
  --world-config black-hole-horizon-scale=0 & svc=$!
# Wait for the service to own its bus name before anything calls it. A call to
# a name nobody owns makes the bus start whatever the host has installed under
# that name, and that copy then races this one for the name (#36). Asking the
# daemon does not touch the name; a fixed sleep races on slow runs.
ready=0
for i in $(seq 1 100); do
 if gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
    --method org.freedesktop.DBus.NameHasOwner org.nachotek.GalacticChaos.WorldService 2>/dev/null \
    | grep -q true; then ready=1; break; fi
 sleep .1
done
test "$ready" = 1 || { echo "WorldService never appeared on the bus" >&2; exit 1; }
# The owner is the service started above. Read until it serves a live tick.
ready=0
for i in $(seq 1 60); do
 if "$CLIENT" read > "$WORKDIR/client-a" 2>/dev/null; then ready=1; break; fi
 sleep .1
done
test "$ready" = 1 || { echo "WorldService never served a live Snapshot" >&2; exit 1; }
# Ids are stable across snapshots while the simulation steps.
"$CLIENT" stable > "$WORKDIR/client-stable"
# QueryDelta catch-up from the cursor and gap/fallback signalling.
"$CLIENT" delta > "$WORKDIR/client-delta"
# Real simulated motion: tick advances and objects move under the fixed seed.
"$CLIENT" motion > "$WORKDIR/client-motion"
cat "$WORKDIR/client-a" "$WORKDIR/client-stable" "$WORKDIR/client-delta" "$WORKDIR/client-motion"
