#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
UDID="${1:?Usage: bash scripts/launch_device.sh DEVICE_UDID [BUNDLE_ID]}"
BUNDLE_ID="${2:-app.lintel.windows}"
mkdir -p "$ROOT/work"
JSON="$ROOT/work/device_launch.json"
# Existing processes are not killed: shut down Windows and close Lintel yourself first.
xcrun devicectl device process launch --start-stopped --device "$UDID" --json-output "$JSON" "$BUNDLE_ID"
read -r PID CORE_ID < <(python3 - "$JSON" "$UDID" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
print(d['result']['process']['processIdentifier'], d.get('result', {}).get('device', {}).get('identifier') or sys.argv[2])
PY
)
PYTHONPATH="$ROOT/scripts" xcrun lldb -b \
    -o "script lldb.debugger.SetAsync(False)" \
    -o "device select $CORE_ID" \
    -o "device process attach -p $PID" \
    -o "command script import $ROOT/scripts/_lldb_txm_jit.py" \
    -o "txm_jit_run"
