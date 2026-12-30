#!/usr/bin/env bash
# ios.sh APP OUT: plays test/ios.txt in a simulator against the pretend server, with pictures.
set -uo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"; APP="$1"; OUT="$(mkdir -p "$2" && cd "$2" && pwd)"; W="$(mktemp -d)"; ID_=uk.co.jzmxl.jelly5
python3 "$R/port/host/server.py" 8096 "$W/server.log" > "$W/server.out" 2>&1 & SERVER=$!
trap 'kill $SERVER' EXIT
for i in $(seq 240); do grep -q ready "$W/server.out" && break; sleep 0.5; done; cat "$W/server.out"
SIM=$(xcrun simctl list devices available -j | python3 -c "import json,sys;print([d['udid'] for v in json.load(sys.stdin)['devices'].values() for d in v if 'Pro Max' in d['name']][-1])")
xcrun simctl boot "$SIM"; xcrun simctl bootstatus "$SIM" -b > /dev/null
xcrun simctl install "$SIM" "$APP"
cp "$R/test/ios.txt" "$W/script"
[ "$(uname -m)" = x86_64 ] && export SIMCTL_CHILD_JELLY5_NO_PICTURE=1   # no graphics chip there
SIMCTL_CHILD_JELLY5_SCRIPT="$W/script" xcrun simctl launch --console-pty "$SIM" "$ID_" > "$OUT/app.log" 2>&1 &
END=$((SECONDS + 600))
while [ $SECONDS -lt $END ] && [ ! -e "$W/script.done" ]; do
  for f in "$W"/script.[0-9]*; do [ -e "$f" ] && { sleep 0.5; xcrun simctl io "$SIM" screenshot "$OUT/${f##*script.}.png" > /dev/null 2>&1; echo "took ${f##*script.}"; rm -f "$f"; }; done
  sleep 0.2
done
[ -e "$W/script.done" ] && echo "script finished" || { echo "SCRIPT DID NOT FINISH"; BAD=1; }
xcrun simctl list -j > /dev/null; xcrun simctl spawn "$SIM" launchctl list | grep -q "$ID_" || { echo "THE APP IS NOT RUNNING"; BAD=1; }
cp "$W/server.log" "$OUT/server.log"; tail -40 "$OUT/app.log"
grep -q "Sessions/Playing/Progress" "$W/server.log" || { echo "NOTHING WAS PLAYED"; BAD=1; }
find ~/Library/Logs/DiagnosticReports -name "Jelly5*" -newer "$W/script" -exec cp {} "$OUT/" \; 2>/dev/null
exit ${BAD:-0}
