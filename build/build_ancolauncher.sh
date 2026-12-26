#!/bin/bash
set -e

SDK=/home/dell/ohos-sdk/linux
NODE=/home/dell/ohos-sdk/node/bin/node
JAVA="/mnt/c/Program Files/Eclipse Adoptium/jdk-25.0.5.8-hotspot/bin/java.exe"
PROJ=/mnt/c/Users/Dell/Desktop/hmosnext4bangkk/hmos2bangkk/src/ancolauncher
WORK=/home/dell/ancolauncher_build
OUT=/home/dell/hmos2bangkk-work

rm -rf "$WORK"
mkdir -p "$WORK/res_out" "$WORK/hap_stage/ets" "$WORK/hap_stage/libs/arm64-v8a" "$WORK/ets_build" "$WORK/cache"

# 0. Create merged module.json for restool
python3 - <<PY
import json
with open("$PROJ/AppScope/app.json5") as f: app = json.load(f)["app"]
with open("$PROJ/entry/src/main/module.json5") as f: mod = json.load(f)["module"]
merged = {
  "app": {
    "bundleName": app["bundleName"],
    "bundleType": "app",
    "vendor": app["vendor"],
    "versionCode": app["versionCode"],
    "versionName": app["versionName"],
    "minAPIVersion": 12,
    "targetAPIVersion": 12,
    "apiReleaseType": "Release",
    "compileSdkVersion": "5.0.0.71",
    "compileSdkType": "OpenHarmony",
    "appEnvironments": [],
    "icon": app["icon"],
    "label": app["label"]
  },
  "module": mod
}
merged["module"]["compileMode"] = "esmodule"
with open("$WORK/merged_module.json", "w") as f:
  json.dump(merged, f, indent=2)
PY

# 1. Compile resources with restool (Stage model: -i <module_dir> with module.json + resources/)
mkdir -p "$WORK/res_src/resources/base/element" "$WORK/res_src/resources/base/media" "$WORK/res_src/resources/base/profile"
cp -r "$PROJ/AppScope/resources/"* "$WORK/res_src/resources/"
cp -r "$PROJ/entry/src/main/resources/"* "$WORK/res_src/resources/"
cp "$WORK/merged_module.json" "$WORK/res_src/module.json"
python3 - <<PY
import json
with open("$PROJ/AppScope/resources/base/element/string.json") as f: s1 = json.load(f)["string"]
with open("$PROJ/entry/src/main/resources/base/element/string.json") as f: s2 = json.load(f)["string"]
with open("$WORK/res_src/resources/base/element/string.json", "w") as f: json.dump({"string": s1 + s2}, f, indent=2)
PY

"$SDK/toolchains/restool" \
  -i "$WORK/res_src" \
  -p com.ari.ancolauncher \
  -o "$WORK/res_out" \
  -r "$WORK/res_out/ResourceTable.txt" \
  -f

# 2. Compile native NAPI library
"$SDK/native/llvm/bin/aarch64-unknown-linux-ohos-clang++" \
  -shared -fPIC -O2 -std=c++17 -Wall -Wextra -Werror \
  "$PROJ/entry/src/main/cpp/anco_napi.cpp" \
  -lace_napi.z -lace_ndk.z -lnative_window -lhilog_ndk.z -lpthread \
  -o "$WORK/hap_stage/libs/arm64-v8a/libanco_napi.so"

cp "$SDK/native/llvm/lib/aarch64-linux-ohos/libc++_shared.so" "$WORK/hap_stage/libs/arm64-v8a/"

# 3. Compile ArkTS (.ets) -> modules.abc using ets-loader rollup
export PATH="/home/dell/ohos-sdk/node/bin:$PATH"
export aceModuleRoot="$PROJ/entry/src/main/ets"
export aceModuleBuild="$WORK/ets_build"
export aceBuildJson="$WORK/aceBuild.json"
export appResource="$WORK/res_out/ResourceTable.txt"
export cachePath="$WORK/cache"
export aceModuleJsonPath="$WORK/merged_module.json"
export compileMode="esmodule"
export buildMode="release"
export runtimeOS="OpenHarmony"
export sdkInfo="true"
export aceProfilePath="$WORK/res_out/resources/base/profile"

cat > "$WORK/aceBuild.json" <<EOF
{
  "appProjectPath": "$PROJ",
  "modulePath": "$PROJ/entry",
  "compileMode": "esmodule",
  "projectModel": "stage",
  "moduleName": "entry",
  "bundleName": "com.ari.ancolauncher",
  "minAPIVersion": 12,
  "targetAPIVersion": 12,
  "apiVersion": 12,
  "deviceType": ["phone", "tablet"],
  "entryObj": {
    "entryability/EntryAbility": "$PROJ/entry/src/main/ets/entryability/EntryAbility.ets",
    "androidappability/AndroidAppAbility": "$PROJ/entry/src/main/ets/androidappability/AndroidAppAbility.ets",
    "pages/Index": "$PROJ/entry/src/main/ets/pages/Index.ets",
    "pages/AndroidWindow": "$PROJ/entry/src/main/ets/pages/AndroidWindow.ets"
  },
  "patchConfig": {}
}
EOF

cd "$SDK/ets/build-tools/ets-loader"
"$NODE" ./node_modules/webpack-cli/bin/cli.js --config ./webpack.config.js

# Re-export default class from webpack-wrapped UIAbility modules for esmodule Stage runtime
python3 - <<PY
import re
for rel in ("entryability/EntryAbility.js", "androidappability/AndroidAppAbility.js"):
  p = "$WORK/ets_build/" + rel
  txt = open(p).read()
  m = re.match(r"var (_cb[0-9a-f]+);", txt)
  if m:
    txt += f"\nexport default {m.group(1)}['default'];\n"
    open(p, "w").write(txt)
PY

cat > "$WORK/filesInfo.txt" <<EOF
$WORK/ets_build/entryability/EntryAbility.js;com.ari.ancolauncher/entry/ets/entryability/EntryAbility;esm;entry/src/main/ets/entryability/EntryAbility.ets;entry
$WORK/ets_build/androidappability/AndroidAppAbility.js;com.ari.ancolauncher/entry/ets/androidappability/AndroidAppAbility;esm;entry/src/main/ets/androidappability/AndroidAppAbility.ets;entry
$WORK/ets_build/pages/Index.js;com.ari.ancolauncher/entry/ets/pages/Index;esm;entry/src/main/ets/pages/Index.ets;entry
$WORK/ets_build/pages/AndroidWindow.js;com.ari.ancolauncher/entry/ets/pages/AndroidWindow;esm;entry/src/main/ets/pages/AndroidWindow.ets;entry
EOF
"$SDK/ets/build-tools/ets-loader/bin/ark/build/bin/es2abc" \
  "@$WORK/filesInfo.txt" --merge-abc --target-api-version 12 --output "$WORK/hap_stage/ets/modules.abc"

cp "$WORK/res_out/resources.index" "$WORK/hap_stage/resources.index"
cp -r "$WORK/res_out/resources" "$WORK/hap_stage/resources"

# Update module.json with resource IDs from ResourceTable.txt
python3 - <<PY
import json
ids = {}
with open("$WORK/res_out/ResourceTable.txt") as f:
  for line in f:
    parts = line.strip().split()
    if len(parts) == 3:
      ids[(parts[0], parts[1])] = int(parts[2], 16)
with open("$WORK/merged_module.json") as f:
  m = json.load(f)
if ("media", "app_icon") in ids: m["app"]["iconId"] = ids[("media", "app_icon")]
if ("string", "app_name") in ids: m["app"]["labelId"] = ids[("string", "app_name")]
if ("profile", "main_pages") in ids: m["module"]["pagesId"] = ids[("profile", "main_pages")]
for ab in m["module"].get("abilities", []):
  if ("media", "icon") in ids:
    ab["iconId"] = ids[("media", "icon")]
    ab["startWindowIconId"] = ids[("media", "icon")]
  if ("string", "EntryAbility_label") in ids: ab["labelId"] = ids[("string", "EntryAbility_label")]
  if ("string", "EntryAbility_desc") in ids: ab["descriptionId"] = ids[("string", "EntryAbility_desc")]
  if ("color", "start_window_background") in ids: ab["startWindowBackgroundId"] = ids[("color", "start_window_background")]
with open("$WORK/hap_stage/module.json", "w") as f:
  json.dump(m, f, indent=2)
PY

# 4. Pack HAP
"$JAVA" -jar "$(wslpath -w "$SDK/toolchains/lib/app_packing_tool.jar")" \
  --mode hap \
  --json-path "$(wslpath -w "$WORK/hap_stage/module.json")" \
  --resources-path "$(wslpath -w "$WORK/hap_stage/resources")" \
  --index-path "$(wslpath -w "$WORK/hap_stage/resources.index")" \
  --ets-path "$(wslpath -w "$WORK/hap_stage/ets")" \
  --lib-path "$(wslpath -w "$WORK/hap_stage/libs")" \
  --out-path "$(wslpath -w "$OUT/ancolauncher-unsigned.hap")" \
  --force true

# 5. Sign profile + HAP using Anco Local CA (trusted in /system/etc/security/trusted_root_ca.json)
P12=/home/dell/ohos-sdk/anco_local.p12
python3 - <<PY
import json
with open("$SDK/toolchains/lib/UnsgnedReleasedProfileTemplate.json") as f:
  prof = json.load(f)
prof["bundle-info"]["bundle-name"] = "com.ari.ancolauncher"
with open("/home/dell/ohos-sdk/anco_local_app.cer") as f:
  txt = f.read()
first_cert = txt.split("-----END CERTIFICATE-----")[0] + "-----END CERTIFICATE-----\n"
prof["bundle-info"]["distribution-certificate"] = first_cert
with open("$WORK/LocalReleaseProfile.json", "w") as f:
  json.dump(prof, f, indent=2)
PY

"$JAVA" -jar "$(wslpath -w "$SDK/toolchains/lib/hap-sign-tool.jar")" sign-profile \
  -keyAlias "anco_profile" -signAlg "SHA256withECDSA" -mode "localSign" \
  -profileCertFile "$(wslpath -w "/home/dell/ohos-sdk/anco_local_profile.cer")" \
  -inFile "$(wslpath -w "$WORK/LocalReleaseProfile.json")" \
  -keystoreFile "$(wslpath -w "$P12")" -keystorePwd "123456" -keyPwd "123456" \
  -outFile "$(wslpath -w "$WORK/ancolauncher_local.p7b")" </dev/null

"$JAVA" -jar "$(wslpath -w "$SDK/toolchains/lib/hap-sign-tool.jar")" sign-app \
  -keyAlias "anco_app" -signAlg "SHA256withECDSA" -mode "localSign" \
  -appCertFile "$(wslpath -w "/home/dell/ohos-sdk/anco_local_app.cer")" \
  -profileFile "$(wslpath -w "$WORK/ancolauncher_local.p7b")" \
  -inFile "$(wslpath -w "$OUT/ancolauncher-unsigned.hap")" \
  -keystoreFile "$(wslpath -w "$P12")" -keystorePwd "123456" -keyPwd "123456" \
  -outFile "$(wslpath -w "$OUT/ancolauncher-signed.hap")" </dev/null

ls -lh "$OUT/ancolauncher-signed.hap"
