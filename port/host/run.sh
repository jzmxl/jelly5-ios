#!/usr/bin/env bash
# run.sh SCRIPT [clean]: plays a script against a fresh pretend server.
R="$(cd "$(dirname "$0")/../.." && pwd)"; O="${OUT:-/tmp/jelly5-host}"; D="$O/data"; [[ "${2:-}" == keep ]] || rm -rf "$D"; mkdir -p "$D"
pkill -f "host/server.py 8096" 2>/dev/null; python3 "$R/port/host/server.py" 8096 "$O/server.log" > "$O/server.out" 2>&1 & S=$!
for i in $(seq 100); do grep -q ready "$O/server.out" 2>/dev/null && break; sleep 0.2; done
script="$(realpath "$1")"; cd "$D" && JELLY5_ASSETS="$R/app/assets" JELLY5_PORT="$R/port" timeout "${LIMIT:-150}" "$O/jelly5" < "$script" 2> "$O/app.err"; echo "exit $?"; kill $S
