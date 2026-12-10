#!/usr/bin/env bash
# Ticket #24 / #19: live lifecycle proof on a disposable session bus.
# Runs the real WorldService binary and the real WorldServiceClient bridge
# through three scenarios, each spawning its own service lifetime:
#   ghost    supernova/black-hole removals are dropped by a connected client
#   bigbang  a universe restart replaces objects under a connected client
#   owner    killing the authority discards the cursor and refetches a Snapshot
set -euo pipefail

: "${WORLDSERVICE:?WORLDSERVICE must point at the built service binary}"
: "${LIFECYCLE_CLIENT:?LIFECYCLE_CLIENT must point at the built live lifecycle client}"

ulimit -c 0
export WORLDSERVICE

for mode in ghost bigbang owner; do
    echo "--- lifecycle: ${mode} ---"
    "$LIFECYCLE_CLIENT" "$mode"
done
