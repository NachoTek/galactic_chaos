#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "$0")"
remote_source=$(base64 -w0 forward.py)
ssh -o BatchMode=yes -o ExitOnForwardFailure=yes \
  -o ServerAliveInterval=15 -o ServerAliveCountMax=2 \
  -R 127.0.0.1:18776:127.0.0.1:18776 opsdocker \
  "exec python3 -c \"import base64; exec(base64.b64decode('$remote_source'))\"" \
  < <(sleep infinity) &
ssh_pid=$!
trap 'kill "$ssh_pid" 2>/dev/null || true' EXIT
wait "$ssh_pid"
