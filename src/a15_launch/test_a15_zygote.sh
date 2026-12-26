#!/system/bin/sh
export PATH=/system/bin:/apex/com.android.runtime/bin:/apex/com.android.art/bin:/apex/com.android.sdkext/bin
export ANDROID_ROOT=/system
export ANDROID_DATA=/data
export ANDROID_STORAGE=/storage
export ANDROID_ART_ROOT=/apex/com.android.art
export ANDROID_I18N_ROOT=/apex/com.android.i18n
export ANDROID_TZDATA_ROOT=/apex/com.android.tzdata
export LD_LIBRARY_PATH=/system/lib64:/apex/com.android.runtime/lib64/bionic:/apex/com.android.art/lib64:/apex/com.android.i18n/lib64:/apex/com.android.conscrypt/lib64:/system_ext/lib64:/product/lib64
for d in /apex/*/lib64; do
  [ -d "$d" ] && LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$d"
done
export LD_PRELOAD=/system/lib64/liblog_shim.so

mkdir -p /data/dalvik-cache/arm64 /data/system /data/user/0 /data/user_de/0 /data/app /data/misc/profiles/cur/0 /data/misc/profiles/ref /data/anr /data/tombstones /storage/emulated/0 /mnt/user/0 /mnt/expand /mnt/runtime/full /mnt/pass_through/0 /mnt/androidwritable/0 /data_mirror /sdcard

echo "=== linkerconfig ==="
{
  echo '<?xml version="1.0" encoding="utf-8"?>'
  echo '<apex-info-list>'
  for d in /apex/*/; do
    n=${d#/apex/}
    n=${n%/}
    echo "  <apex-info moduleName=\"$n\" modulePath=\"/apex/$n\" preinstalledModulePath=\"/system/apex/$n.apex\" versionCode=\"350000000\" isFactory=\"true\" isActive=\"true\" />"
  done
  echo '</apex-info-list>'
} > /apex/apex-info-list.xml
/apex/com.android.runtime/bin/linkerconfig --target /linkerconfig 2>&1 || true
ls -la /linkerconfig/ld.config.txt 2>&1 || true
grep -c com_android_art /linkerconfig/ld.config.txt 2>&1 || true
unset LD_LIBRARY_PATH

/system/bin/servicemanager >/tmp/sm.log 2>&1 &
SM_PID=$!
sleep 1
/apex/com.android.os.statsd/bin/statsd >/tmp/statsd.log 2>&1 &
STATSD_PID=$!
/system/bin/a15_stubs >/tmp/stubs.log 2>&1 &
STUBS_PID=$!
mkdir -p /data/tombstones /data/anr /data/resource-cache
chmod 0777 /data/tombstones /data/anr /data/resource-cache
/system/bin/idmap2d </dev/null >/tmp/idmap2d.log 2>&1 &
IDMAP_PID=$!
/system/bin/tombstoned </dev/null >/tmp/tombstoned.log 2>&1 &
TOMB_PID=$!
/system/bin/lmkd </dev/null >/tmp/lmkd.log 2>&1 &
LMKD_PID=$!
for fdvar in ANDROID_SOCKET_tombstoned_crash ANDROID_SOCKET_tombstoned_intercept ANDROID_SOCKET_tombstoned_java_trace ANDROID_SOCKET_lmkd; do
  eval "fdval=\${$fdvar:-}"
  if [ -n "$fdval" ]; then
    eval "exec ${fdval}>&-"
    unset $fdvar
  fi
done
/system/bin/hwservicemanager >/tmp/hwsm.log 2>&1 &
HWSM_PID=$!
LD_LIBRARY_PATH=/system/lib64:/system_ext/lib64:/vendor/lib64/hw /system/bin/surfaceflinger >/tmp/sf.log 2>&1 &
SF_PID=$!
i=0
while [ $i -lt 10 ]; do
  /system/bin/service list 2>/dev/null | grep -q "SurfaceFlingerAIDL" && break
  sleep 1
  i=$((i + 1))
done
echo "SF wait: ${i}s"

/apex/com.android.sdkext/bin/derive_classpath /tmp/cp.sh
while read -r cmd var val; do
  if [ "$cmd" = "export" ] && [ -n "$var" ]; then
    export "$var=$val"
  fi
done < /tmp/cp.sh

echo "BOOTCLASSPATH_LEN=${#BOOTCLASSPATH} SYSTEMSERVER_LEN=${#SYSTEMSERVERCLASSPATH}"
echo "=== Starting app_process64 (zygote64) ==="
unset LD_LIBRARY_PATH
rm -f /tmp/a15.log /tmp/sys_props.log
touch /tmp/a15.log
chmod 0666 /tmp/a15.log /dev/binder /dev/hwbinder /dev/vndbinder /dev/ashmem /dev/null /dev/zero /dev/urandom /dev/random /dev/kgsl-3d0 /dev/ion 2>/dev/null || true
mkdir -p /data/system/users/0 /data/system_ce/0 /data/system_de/0 /data/misc /data/misc_ce/0 /data/misc_de/0 /data/user/0 /data/user_de/0 /data/data /data/property /data/cache
for pkg in com.android.providers.settings com.motorola.android.providers.settings com.google.android.gms com.android.vending com.android.providers.media com.android.providers.contacts com.android.providers.calendar com.android.providers.telephony; do
  mkdir -p /data/user/0/$pkg/databases /data/user/0/$pkg/shared_prefs /data/user/0/$pkg/files /data/user/0/$pkg/cache
  mkdir -p /data/user_de/0/$pkg/databases /data/user_de/0/$pkg/shared_prefs /data/user_de/0/$pkg/files /data/user_de/0/$pkg/cache
  mkdir -p /data/data/$pkg/databases /data/data/$pkg/shared_prefs /data/data/$pkg/files /data/data/$pkg/cache
done
chmod -R 0777 /data/user /data/user_de /data/data /data/system/users/0
chown -R 1000:1000 /data/system /data/system_ce /data/system_de /data/misc /data/misc_ce /data/misc_de /data/user /data/user_de /data/data /data/property /data/anr /data/tombstones /data/resource-cache /data/cache 2>/dev/null || true
for f in /apex/*/priv-app/*/*.apk; do
  [ -f "$f" ] || continue
  case "$f" in /apex/com.android.tethering/*) continue ;; esac
  b=$(basename "$f" .apk)
  d="/system/priv-app/$b"
  mkdir -p "$d"
  [ -f "$d/$b.apk" ] || cp "$f" "$d/$b.apk"
done
for f in /apex/*/app/*/*.apk; do
  [ -f "$f" ] || continue
  b=$(basename "$f" .apk)
  d="/system/app/$b"
  mkdir -p "$d"
  [ -f "$d/$b.apk" ] || cp "$f" "$d/$b.apk"
done

timeout 55 /system/bin/app_process64 -Xzygote -Ximage:/system/framework/boot.art -Xnoimage-dex2oat /system/bin --zygote --start-system-server --socket-name=zygote </dev/null >/dev/null 2>&1 &
ZYG_PID=$!
rm -f /data/tombstones/tombstone_*
sleep 30
echo "=== Boot progress ==="
grep -E 'MakeSystemReady|SystemReady|BOOT_COMPLETED|StartHome|Starting phase|ActivityTaskManager' /tmp/a15.log | tail -n 25 || true
echo "=== bpf_shim ==="
grep bpf_shim /tmp/a15.log | tail -n 30 || true
echo "=== tombstones ==="
NEW_TB=$(ls -t /data/tombstones/tombstone_?? 2>/dev/null | head -n 1 || true)
[ -n "$NEW_TB" ] && head -n 40 "$NEW_TB" || echo "NO NEW TOMBSTONE"
echo "=== a15.log (filtered tail 35) ==="
grep -v 'cutils-trace' /tmp/a15.log | grep -v 'jniClatCoordinator' | tail -n 35 || true
echo "=== service list (count & key) ==="
/system/bin/service list 2>/dev/null | wc -l || true
/system/bin/service list 2>/dev/null | grep -E 'package:|activity:|window:|input:|SurfaceFlinger|jobscheduler|role:' || true
echo "=== GMS/Play packages ==="
/system/bin/cmd package list packages 2>&1 | head -n 15 || true
/system/bin/cmd package list packages 2>&1 | grep -iE 'gms|vending|gsf' || true
echo "=== SystemServerTiming (tail 20) ==="
grep -E 'SystemServerTiming|SystemServiceManager|FATAL|Exception' /tmp/a15.log | tail -n 20 || true
echo "=== stubs.log (tail) ==="
tail -n 25 /tmp/stubs.log 2>&1 || true
echo "=== health in a15.log ==="
grep -B 3 -A 6 'HealthInfo.readFromParcel' /tmp/a15.log | head -n 20 || true
grep -i health /tmp/a15.log | head -n 15 || true
echo "=== a15.log (no cutils-trace, last 40) ==="
grep -v 'cutils-trace' /tmp/a15.log | tail -n 40 || true
cp /tmp/a15.log /data/a15_last.log 2>/dev/null || true
cp /tmp/stubs.log /data/stubs_last.log 2>/dev/null || true
kill -9 $ZYG_PID $SF_PID $SM_PID $STATSD_PID $STUBS_PID $INSTALLD_PID $HWSM_PID $TOMB_PID $IDMAP_PID $LMKD_PID 2>/dev/null || true
