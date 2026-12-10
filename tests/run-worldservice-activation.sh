#!/usr/bin/env bash
# Live D-Bus activation proof for the WorldService (v1.1 topology).
#
# The service is NEVER launched directly here. The script installs the normal
# .service description inside a private XDG_DATA_HOME and lets the session bus
# activate it with NO arguments and NO topology environment, exactly like a
# production login. The client then supplies the real output union.
set -euo pipefail

: "${WORLDSERVICE:?WORLDSERVICE must point at the built service binary}"
: "${ACTIVATION_CLIENT:?ACTIVATION_CLIENT must point at the built activation client}"

ulimit -c 0

if [ -z "${GC_ACTIVATION_INNER:-}" ]; then
    ROOT=$(mktemp -d "${TMPDIR:-/tmp}/gc-activation.XXXXXX")
    mkdir -p "$ROOT/share/dbus-1/services"
    cat > "$ROOT/share/dbus-1/services/org.nachotek.GalacticChaos.WorldService.service" <<EOF
[D-BUS Service]
Name=org.nachotek.GalacticChaos.WorldService
Exec=$WORLDSERVICE
EOF
    export XDG_DATA_HOME="$ROOT/share"
    export GC_ACTIVATION_ROOT="$ROOT"
    # dbus-daemon reads service files from XDG_DATA_HOME at startup, so the
    # private bus must be started only after the file is in place.
    exec dbus-run-session -- env \
        GC_ACTIVATION_INNER=1 \
        GC_ACTIVATION_ROOT="$ROOT" \
        XDG_DATA_HOME="$XDG_DATA_HOME" \
        bash "$0"
fi

cleanup() {
    rm -rf "${GC_ACTIVATION_ROOT:-}" 2>/dev/null || true
}
trap cleanup EXIT

TOPOLOGY_SERVICE="$XDG_DATA_HOME/dbus-1/services/org.nachotek.GalacticChaos.WorldService.service"
if [ ! -f "$TOPOLOGY_SERVICE" ]; then
    echo "activation: service file missing at $TOPOLOGY_SERVICE" >&2
    exit 1
fi
echo "activation: bus-activated service file ${TOPOLOGY_SERVICE}"
echo "activation: Exec=$(sed -n 's/^Exec=//p' "$TOPOLOGY_SERVICE")"

# Prove the activated path sees no topology from the environment.
unset GALACTIC_CHAOS_TOPOLOGY GALACTIC_CHAOS_TOPOLOGY_JSON GALACTIC_CHAOS_SEED GALACTIC_CHAOS_SPEED

"$ACTIVATION_CLIENT"
