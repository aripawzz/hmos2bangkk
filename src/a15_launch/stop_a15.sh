#!/bin/sh
# Cleanly stop Android 15 container and HarmonyOS display overlay
if [ -f /data/local/tmp/a15_container.pid ]; then
  CPID=$(cat /data/local/tmp/a15_container.pid)
  kill -TERM "$CPID" 2>/dev/null || true
  sleep 1
  kill -9 "$CPID" 2>/dev/null || true
  rm -f /data/local/tmp/a15_container.pid
fi
if [ -f /data/local/tmp/a15_viewer.pid ]; then
  VPID=$(cat /data/local/tmp/a15_viewer.pid)
  kill -TERM "$VPID" 2>/dev/null || true
  sleep 1
  kill -9 "$VPID" 2>/dev/null || true
  rm -f /data/local/tmp/a15_viewer.pid
fi
pkill -TERM a15_viewer 2>/dev/null || true
pkill -9 a15_launch 2>/dev/null || true
pkill -9 a15_fb_stream 2>/dev/null || true
pkill -9 surfaceflinger 2>/dev/null || true
pkill -9 a15_stubs 2>/dev/null || true
pkill -9 servicemanager 2>/dev/null || true
pkill -9 hwservicemanager 2>/dev/null || true
pkill -9 app_process64 2>/dev/null || true
echo "Android 15 stopped cleanly."
