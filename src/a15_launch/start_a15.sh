#!/bin/sh
# Start live interactive Android 15 container on HarmonyOS NEXT display
# Usage: /data/local/tmp/start_a15.sh [duration_seconds]   (default: 180s safety timeout; 0 = infinite)
DURATION=${1:-180}

/data/local/tmp/stop_a15.sh >/dev/null 2>&1 || true
power-shell wakeup >/dev/null 2>&1 || true

rm -f /data/local/tmp/a15_viewer.log /data/local/tmp/a15_live_run.log /data/local/tmp/a15_viewer.pid /data/local/tmp/a15_container.pid

/data/local/tmp/a15_viewer </dev/null >/data/local/tmp/a15_viewer.log 2>&1 &
VPID=$!
echo "$VPID" > /data/local/tmp/a15_viewer.pid
sleep 1

/data/local/tmp/a15_launch /data/local/tmp/a15_full /system/bin/sh /run_a15_live.sh "$DURATION" </dev/null >/data/local/tmp/a15_live_run.log 2>&1 &
CPID=$!
echo "$CPID" > /data/local/tmp/a15_container.pid

# Background watcher: when container exits, cleanly stop a15_viewer so HarmonyOS returns immediately
(
  while kill -0 "$CPID" 2>/dev/null; do
    sleep 1
  done
  kill -TERM "$VPID" 2>/dev/null || true
) </dev/null >/dev/null 2>&1 &

echo "Starting Android 15 container (viewer PID=$VPID, container PID=$CPID, timeout=${DURATION}s)..."
i=0
while [ $i -lt 55 ]; do
  if grep -q "A15_SETTINGS_LAUNCHED" /data/local/tmp/a15_live_run.log 2>/dev/null; then
    power-shell wakeup >/dev/null 2>&1 || true
    echo "Android 15 is LIVE on screen! Run /data/local/tmp/stop_a15.sh to exit back to HarmonyOS."
    exit 0
  fi
  sleep 1
  i=$((i + 1))
done
echo "Timed out waiting for A15_SETTINGS_LAUNCHED (check /data/local/tmp/a15_live_run.log)"
exit 1
