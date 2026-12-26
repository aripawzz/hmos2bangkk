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

mkdir -p /data/dalvik-cache/arm64 /data/system /data/system/users/0 /data/system_ce/0 /data/system_de/0 /data/user/0 /data/user_de/0 /data/app /data/misc/profiles/cur/0 /data/misc/profiles/ref /data/anr /data/tombstones /storage/emulated/0 /mnt/user/0/emulated/0 /mnt/expand /mnt/runtime/full /mnt/pass_through/0 /mnt/androidwritable/0 /mnt/installer/0 /data_mirror /sdcard
for pkg in com.android.settings com.android.systemui com.google.android.setupwizard com.android.providers.settings com.motorola.android.providers.settings com.google.android.networkstack com.google.android.networkstack.tethering com.google.android.permissioncontroller com.android.phone com.motorola.launcher3 com.google.android.gms com.android.vending; do
  mkdir -p "/data/user/0/$pkg/cache" "/data/user/0/$pkg/code_cache" "/data/user/0/$pkg/files" "/data/user/0/$pkg/databases"
  mkdir -p "/data/user_de/0/$pkg/cache" "/data/user_de/0/$pkg/code_cache" "/data/user_de/0/$pkg/files" "/data/user_de/0/$pkg/databases"
done
chmod -R 0777 /data/user/0 /data/user_de/0 /mnt/installer/0 /mnt/androidwritable/0 /storage/emulated/0 2>/dev/null || true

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
APEX_PATHS="/system/lib64:/system_ext/lib64:/product/lib64:/vendor/lib64:/vendor/lib64/egl:/vendor/lib64/hw"
APEX_NS="system,sphal,vndk,rs"
for d in /apex/*/; do
  n=${d#/apex/}
  n=${n%/}
  [ -d "${d}lib64" ] && APEX_PATHS="$APEX_PATHS:${d}lib64"
  ns=$(echo "$n" | tr '.-' '__')
  APEX_NS="$APEX_NS,$ns"
done
{
  echo "dir.system = /system/bin/"
  echo "dir.system = /system_ext/bin/"
  echo "dir.system = /vendor/bin/"
  echo "dir.system = /apex/"
  echo ""
  echo "[system]"
  echo "additional.namespaces = $APEX_NS"
  echo "namespace.default.isolated = false"
  echo "namespace.default.visible = true"
  echo "namespace.default.search.paths = /apex/com.android.runtime/lib64/bionic:$APEX_PATHS"
  echo "namespace.default.links = system,sphal"
  echo "namespace.default.link.system.allow_all_shared_libs = true"
  echo "namespace.default.link.sphal.allow_all_shared_libs = true"
  echo "namespace.system.isolated = false"
  echo "namespace.system.visible = true"
  echo "namespace.system.search.paths = $APEX_PATHS"
  echo "namespace.system.permitted.paths = /system:/system_ext:/product:/vendor:/apex:/data"
  echo "namespace.system.links = default,sphal"
  echo "namespace.system.link.default.allow_all_shared_libs = true"
  echo "namespace.system.link.sphal.allow_all_shared_libs = true"
  echo "namespace.sphal.isolated = false"
  echo "namespace.sphal.visible = true"
  echo "namespace.sphal.search.paths = /vendor/lib64:/vendor/lib64/egl:/vendor/lib64/hw:$APEX_PATHS"
  echo "namespace.sphal.permitted.paths = /vendor:/system:/system_ext:/product:/apex:/data"
  echo "namespace.sphal.links = default,system"
  echo "namespace.sphal.link.default.allow_all_shared_libs = true"
  echo "namespace.sphal.link.system.allow_all_shared_libs = true"
  for extra in vndk rs; do
    echo "namespace.${extra}.isolated = false"
    echo "namespace.${extra}.visible = true"
    echo "namespace.${extra}.search.paths = /vendor/lib64:$APEX_PATHS"
    echo "namespace.${extra}.links = default,system,sphal"
    echo "namespace.${extra}.link.default.allow_all_shared_libs = true"
    echo "namespace.${extra}.link.system.allow_all_shared_libs = true"
    echo "namespace.${extra}.link.sphal.allow_all_shared_libs = true"
  done
  for d in /apex/*/; do
    n=${d#/apex/}
    n=${n%/}
    ns=$(echo "$n" | tr '.-' '__')
    echo "namespace.${ns}.isolated = false"
    echo "namespace.${ns}.visible = true"
    echo "namespace.${ns}.search.paths = ${d}lib64:$APEX_PATHS"
    echo "namespace.${ns}.permitted.paths = /apex:/system:/system_ext:/product:/vendor:/data"
    echo "namespace.${ns}.links = default,system,sphal"
    echo "namespace.${ns}.link.default.allow_all_shared_libs = true"
    echo "namespace.${ns}.link.system.allow_all_shared_libs = true"
    echo "namespace.${ns}.link.sphal.allow_all_shared_libs = true"
  done
} > /linkerconfig/ld.config.txt
unset LD_LIBRARY_PATH

/system/bin/servicemanager >/tmp/sm.log 2>&1 &
SM_PID=$!
sleep 1
/apex/com.android.os.statsd/bin/statsd >/tmp/statsd.log 2>&1 &
STATSD_PID=$!
/system/bin/a15_stubs >/tmp/stubs.log 2>&1 &
STUBS_PID=$!
mkdir -p /data/tombstones /data/anr /data/resource-cache /data/misc/keystore
chmod 0777 /data/tombstones /data/anr /data/resource-cache /data/misc/keystore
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
sleep 1
LD_LIBRARY_PATH=/vendor/lib64:/vendor/lib64/hw:/system/lib64:/system_ext/lib64 /vendor/bin/hw/vendor.qti.hardware.display.allocator-service >/tmp/qti_alloc.log 2>&1 &
ALLOC_PID=$!
sleep 1
LD_LIBRARY_PATH=/vendor/lib64:/vendor/lib64/hw:/vendor/lib64/egl:/system/lib64:/system_ext/lib64 /system/bin/surfaceflinger >/tmp/sf.log 2>&1 &
SF_PID=$!
i=0
while [ $i -lt 10 ]; do
  /system/bin/service list 2>/dev/null | grep -q "SurfaceFlingerAIDL" && break
  sleep 1
  i=$((i + 1))
done

/apex/com.android.sdkext/bin/derive_classpath /tmp/cp.sh
while read -r cmd var val; do
  if [ "$cmd" = "export" ] && [ -n "$var" ]; then
    export "$var=$val"
  fi
done < /tmp/cp.sh

unset LD_LIBRARY_PATH
rm -f /tmp/a15.log /data/a15_settings.png
rm -rf /data/system_de/0/spblob /data/system/locksettings.db*
touch /tmp/a15.log
chmod 0666 /tmp/a15.log /dev/binder /dev/hwbinder /dev/vndbinder /dev/ashmem /dev/null /dev/zero /dev/urandom /dev/random /dev/kgsl-3d0 /dev/ion 2>/dev/null || true

timeout 75 /system/bin/app_process64 -Xzygote -Ximage:/system/framework/boot.art -Xnoimage-dex2oat /system/bin --zygote --start-system-server --socket-name=zygote </dev/null >/dev/null 2>&1 &
ZYG_PID=$!

# Wait for Phase 600 (onStartUser-0)
t=0
while [ $t -lt 35 ]; do
  sleep 2
  t=$((t + 2))
  if grep -q "Starting phase 600" /tmp/a15.log 2>/dev/null; then
    echo "BOOT_PHASE_600 at ${t}s!"
    sleep 8
    break
  fi
done

echo "=== Provisioning device & launching com.android.settings ==="
/system/bin/settings put global device_provisioned 1 2>&1 || true
/system/bin/settings put secure user_setup_complete 1 2>&1 || true
timeout 15 /system/bin/cmd activity start-activity -n com.android.settings/.Settings 2>&1 || true
sleep 8

cp /tmp/a15.log /data/a15_app.log 2>/dev/null || true
cp /tmp/sf.log /data/a15_sf.log 2>/dev/null || true
cp /tmp/stubs.log /data/a15_stubs.log 2>/dev/null || true
cp /tmp/qti_alloc.log /data/a15_qti_alloc.log 2>/dev/null || true

echo "=== Running processes ==="
ps -ef 2>&1 || true

echo "=== Top activity ==="
timeout 5 /system/bin/dumpsys activity top 2>&1 | head -n 35 || true

echo "=== SurfaceFlinger layers ==="
timeout 5 /system/bin/dumpsys SurfaceFlinger --list 2>&1 | head -n 30 || true

echo "=== Trying screencap ==="
timeout 8 /system/bin/screencap -p /data/a15_settings.png 2>&1 || true
ls -la /data/a15_settings.png 2>&1 || true

echo "=== FATAL / AndroidRuntime / Settings log tail ==="
grep -E 'FATAL|AndroidRuntime|ActivityTaskManager|Settings|WindowManager|SurfaceFlinger|Zygote|Process:|Watchdog|died|crashed' /tmp/a15.log | tail -n 50 || true

cp /tmp/a15.log /data/a15_app.log 2>/dev/null || true
cp /tmp/sf.log /data/a15_sf.log 2>/dev/null || true
cp /tmp/stubs.log /data/a15_stubs.log 2>/dev/null || true
cp /tmp/keystore2.log /data/a15_ks.log 2>/dev/null || true
kill -9 $ZYG_PID $SF_PID $SM_PID $STATSD_PID $STUBS_PID $HWSM_PID $TOMB_PID $IDMAP_PID $LMKD_PID $ALLOC_PID 2>/dev/null || true
