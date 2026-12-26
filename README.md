# hmos2bangkk

**HarmonyOS NEXT (HarmonyOS 5.1 / OpenHarmony) for the Motorola Moto G84 5G (`bangkk`, SM6375).**

Forked from [hmos2sweet](https://github.com/tsryzenstech/hmos2sweet) and ported to the **Moto G84 5G (`bangkk`, Snapdragon 695 / Adreno 619)**.

`hmos2bangkk` takes a **HarmonyOS 5 full OTA package** (`update_full_base.zip`) and converts it into a flashable ROM for the Moto G84 5G. Huawei's userspace stays intact while the hardware layer underneath is replaced with:

- a patched **LineageOS 5.4.302-moto (`sm6375`)** kernel with OpenHarmony binder/access_token/EROFS support and autonomous QG battery SOC tracking;
- a unified **`boot.img` + `vendor_boot.img` (v3)** with **`hmos-preinit`** as `/init`, offline charging UI, and **TWRP 3.7.1_12-bangkk bundled directly inside `boot.img`** (so `reboot recovery` / bootloader Recovery Mode boots straight into TWRP with working touch and zero RAM overhead on normal boots);
- **selectable patches** replacing Kirin HALs with Snapdragon 695 equivalents: DRM/KMS 120 Hz display (with 10-bit Gallery scanout), Mesa 26.1 freedreno OpenGL ES + Turnip Vulkan, SM6375 audio + voice call audio, Dual SIM QMI RIL with mobile data switching, Wi-Fi, Bluetooth, GPS, NFC, sensors, under-display Egis fingerprint, Face Unlock with live enrollment preview, and rear `1x`/`0.5x`/front Camera.

> Experimental project. No Huawei or Motorola proprietary ROM images are included in this repository: the build script extracts what it needs from packages you provide. Use for personal/educational purposes only.

---

## Status

| Feature | Status | Notes |
|---|---|---|
| Boot, boot animation, SceneBoard, launcher, setup wizard | ✅ Working | Smooth 120 Hz UI, model reported as `moto g84 5g` |
| Display `1080x2400` @ 120 Hz (DRM/KMS), brightness, DPMS | ✅ Working | 405 dpi, centred punch-hole cutout, 10-bit `ABGR2101010` scanout |
| Gallery photo viewing & thumbnails | ✅ Working | 10-bit composer scanout + software JPEG decode + Turnip Vulkan thumbnails |
| GPU Adreno 619 (Mesa 26.1 freedreno OpenGL ES) | ✅ Working | `GpuApitype=0` (OpenGL ES) default; zero black-box artifacts; Turnip ICD kept for compute/thumbnails |
| Touch (FocalTech/Goodix), volume & power keys | ✅ Working | Works in both HarmonyOS and bundled TWRP |
| Bundled TWRP 3.7.1_12-bangkk Recovery | ✅ Working | Bundled inside `boot.img`; `reboot recovery` boots straight into TWRP with auto-loaded touch/exFAT modules and automatic `misc` BCB clear |
| Wi-Fi (WCN3990 / `wlan.ko`) | ✅ Working | Full connectivity via remoteproc + QMI |
| Bluetooth (WCN3990) & GPS (GNSS over QMI LOC) | ✅ Working | `libbt_vendor.z.so` + `vendorGnssAdapter.so` |
| Audio (speakers, earpiece, headphones, mic, call audio, ringing) | ✅ Working | SM6375 `holi-9370_aw87xxx-snd-card`, `MultiMedia5=9`, `VoiceMMode1/2` via `@sweet_voice_audio` |
| Telephony: Dual SIM, signal, calls, SMS, mobile data switching | ✅ Working | Custom QMI/QRTR RIL (`NAS_GET_SYSTEM_INFO` `0x004D` for both slots, 3-phase `RadioProtocol` + `QMI DSD` DDS switching SIM 1 ↔ SIM 2) |
| Battery percentage, live charging/discharging & offline charging | ✅ Working | Autonomous QG kernel SOC tracking (`0004-qpnp-qg-autonomous-soc.patch`) + `hmos-preinit` offline charging UI |
| Lock screen: PIN / Password | ✅ Working | OpenHarmony REE `user_auth` 3.0 / `pin_auth` 2.1 + software HUKS |
| Fingerprint (under-display Egis optical sensor) | ✅ Working | Enrollment, HBM spotlight, and lock-screen unlock via `qseecomd` + `fp-bridge` *(requires staged Android TEE runtime)* |
| Face Unlock | ✅ Working | Front-camera (`lcam002`) live enrollment preview via SA 942, strict front-only thresholds, 2-face limit (1 primary + 1 alternate) |
| Camera (`1x` main, `0.5x` ultrawide, front) | ✅ Working | Moto G84 CamX HAL via isolated `cambridge` + `sweet_camera_host` HDI v1.0 *(requires staged Android camera runtime)* |
| Sensors (accel, gyro, compass, light, auto-rotate) | ✅ Working | Snapdragon Sensor Core over QRTR/QMI + `hexagonrpcd` |
| Vibration, USB (`hdc` / MTP), SD card & USB OTG | ✅ Working | `ldo_vibrator_mmi`, DWC3 configfs, `storage_daemon` `disk_config` |
| NFC (Samsung SEC-NFC) | 🟡 Experimental | `sec_nfc.ko` + `libnfc_hal_impl_sec.z.so` |
| **VoLTE / IMS** | 🔴 Not working | **Halted**: `IMSA` reports `registration not registered (tech 1, code 0)`; calls use CSFB (2G/3G fallback) |
| **Vulkan `render_service` backend** | 🔴 Not recommended | `render_service` hits `VK_ERROR_DEVICE_LOST` crashes on Turnip; OpenGL ES (`GpuApitype=0`) is forced by default |
| **Android container (`anco` / `ancolauncher`)** | 🧪 WIP / Experimental | Sources in `src/ancod` & `src/ancolauncher`; container feed currently renders black screen |

Tested with: **Huawei Pura 70 HarmonyOS 5.1 full OTA** (`ADY-LGRP3-CHN 205.1.0.128(SP5)`, `update_full_base.zip`) on **Motorola Moto G84 5G (`XT2347-2`, `bangkk`)**.

---

## Known Bugs & Limitations

1. **VoLTE / IMS (Halted)**: Modem IMS registration currently stays unregistered (`ims: registration not registered (tech 1, code 0)`). Voice calls work over CS/CSFB with working call audio and ringing, but VoLTE-only networks will not place voice calls.
2. **Vulkan UI Rendering**: Switching `render_service` to Vulkan (`persist.sys.graphic.GpuApitype=1/2`) causes `VK_ERROR_DEVICE_LOST` crashes and random UI glitches on Adreno 619 / Turnip. Patch `11-gpu-mesa` enforces OpenGL ES (`GpuApitype=0`) for `render_service` while keeping Turnip available for Gallery thumbnails/compute.
3. **Camera & Fingerprint Android Runtime Blobs**: Patches `47-camera` and `51-fingerprint` rely on Moto G84 Android CamX/QSEECOMD userspace runtimes staged in `/data/local/tmp/sweetcam_android` and `/data/local/tmp/fp_test` (not redistributed in this repo due to proprietary Motorola/Qualcomm blobs). Without those staged runtimes, `sweet_camera_host` and `fp-bridge` will remain idle and HarmonyOS boots normally without them.
4. **SELinux Permissive**: Runs with `enforcing=0 hmos.permissive=1`.
5. **No Hardware TEE for Huawei iTrustee**: PIN, Face Unlock, HUKS, and DCM run in REE software mode (`20-userauth-no-tee`, `21-huks-software`, `46-pin-lock`, `48-dcm-stub`).
6. **`fastbootd` After Flashing HarmonyOS**: Stock Android `fastbootd` cannot flash dynamic partitions once HarmonyOS partitions replace Android's in `super`. Use the **bundled TWRP recovery** (`reboot recovery`) + `lpwrite` or `dd` to `/dev/block/mapper/<partition>` instead.
7. **Android Container (`anco`)**: Experimental sources (`src/ancod`, `src/ancolauncher`, `src/a15_launch`) are included in the repository for reference, but the container display feed currently outputs a black screen and is not enabled by default.

---

## Requirements

- **Linux** or **WSL2** (Ubuntu 24.04 tested) with Python 3.8+, `e2fsprogs` (`debugfs`), `erofs-utils`, `unzip`, `curl`.
- ~**25 GB** free disk space for extracted OTA images and work trees.
- A **Huawei Pura 70 HarmonyOS 5.1 full OTA** (`update_full_base.zip`, containing `update.bin`). `fetchfw.py` can locate and download it.
- A **Moto G84 5G (`bangkk`) stock/LineageOS `vendor` image** (`vendor_a.img`) for Qualcomm/Motorola firmware and audio mixer paths (`mixer_paths.xml`, `aw87xxx_acf.bin`, Adreno 619 firmware, Wi-Fi/BT firmware).
- Unlocked bootloader + `fastboot`, `adb`, and `hdc` in `PATH`.

---

## Usage

```sh
git clone https://github.com/aripawzz/hmos2bangkk && cd hmos2bangkk
tools/fetch_tools.sh                     # downloads erofs-utils into tools/bin
python3 hmos2bangkk.py --ota ~/update_full_base.zip --bangkk-rom ~/vendor_a.img --out out
```

Or non-interactively:

```sh
python3 hmos2bangkk.py --ota OTA.zip --bangkk-rom vendor_a.img --patches defaults --out out
python3 hmos2bangkk.py --ota OTA.zip --bangkk-rom vendor_a.img --patches defaults --no-setup-wizard --out out
python3 hmos2bangkk.py --list
```

### Getting the HarmonyOS OTA (`fetchfw`)

```sh
python3 fetchfw.py
python3 fetchfw.py --list
```

---

## Installation

The output folder contains:

| File | Description |
|---|---|
| `system.img`, `vendor.img`, `chip_prod.img`, `sys_prod.img`, `cust.img`, `patch.img` | HarmonyOS logical partitions (flashed into `super`) |
| `boot.img` | Patched 5.4.302 kernel + HarmonyOS ramdisk (`hmos-preinit`) + **bundled TWRP 3.7.1_12-bangkk** |
| `vendor_boot.img`, `dtbo.img` | Stock `bangkk` DTB + HarmonyOS kernel command line + DTBO |
| `install_clean.bat` / `.sh` | First install: wipes Android & userdata, recreates `super` partitions, flashes everything |
| `update_keep_data.bat` / `.sh` | Updates an existing `hmos2bangkk` install while keeping user data |
| `lpwrite` | Static aarch64 super-partition writer for TWRP fallback |
| `get_logs.bat` / `.sh` | Pulls kernel & HarmonyOS logs from TWRP |
| `BUILD_INFO.txt` | Exact OTA version, build timestamp, and patch list |

### Bundled TWRP Recovery (`boot.img`)

Motorola `bangkk` uses Android `boot` v3 + `vendor_boot` v3 without a dedicated `recovery` partition:

- On **normal boot** (`androidboot.force_normal_boot=1`), `hmos-preinit` immediately unlinks `/twrp.cpio.gz` (zero RAM overhead) and boots HarmonyOS.
- On **offline charger boot** (`androidboot.mode=charger`), `hmos-preinit` runs the native DRM/KMS battery charging screen (unplug powers off; hold Power 1.5 s boots HarmonyOS).
- On **recovery boot** (`hdc shell reboot recovery`, `fastboot reboot recovery`, or Bootloader → Recovery Mode, where ABL passes `androidboot.mode=recovery` and omits `force_normal_boot=1`), `hmos-preinit` extracts `/twrp.cpio.gz` into a fresh `tmpfs` in ~0.4 s, switches root to TWRP's `/init`, auto-loads our kernel-matched touch/vibration/charger/exFAT `.ko` modules, and clears the one-shot `boot-recovery` BCB in `misc` so subsequent reboots return cleanly to HarmonyOS.

To flash an updated `vendor.img` directly from bundled TWRP:
```sh
hdc shell reboot recovery
adb wait-for-recovery
adb push vendor.img /tmp/vendor.img
adb shell "umount /vendor 2>/dev/null; dd if=/tmp/vendor.img of=/dev/block/mapper/vendor bs=4M conv=fsync && sync && rm -f /tmp/vendor.img"
adb reboot
```

---

## Repository Layout

```
hmos2bangkk.py          converter (patch selector, OTA extraction, EROFS build, boot/TWRP pack, flash scripts)
fetchfw.py              finds/downloads Pura 70 HarmonyOS 5 OTA packages
lib/                    Python modules: Huawei OTA, EROFS, boot/vendor_boot v3, bangkk ROM blobs, patches, flashgen
patches/NN-name/        selectable patches (patch.json + optional hook.py + files/)
prebuilt/               patched 5.4.302 kernel (Image, bangkk.dtb, dtbo.img), 60+ .ko modules, hmos-preinit, twrp.cpio.gz, lpwrite
src/                    full source code for all custom binaries & patches:
  kernel/                 OpenHarmony 5.4 patcher + autonomous QG battery SOC patch
  preinit/                hmos-preinit (/init: super dm-linear, offline charger UI, bundled TWRP switch_root) + lpwrite
  display/                DRM/KMS composer (10-bit ABGR2101010 scanout) + dma-buf allocator
  mesa/                   Mesa 26.1 patches (Adreno 619 freedreno GLES + Turnip Vulkan)
  audio/                  SM6375 audio VDI HAL (tinyalsa, MultiMedia5, VoiceMMode1/2 call audio)
  ril/                    QMI/QRTR Dual SIM RIL (NAS_GET_SYSTEM_INFO, DSD DDS switch, RadioProtocol, voice/SMS/data)
  camera/                 CamX bridge (cambridge), namespace launcher, OpenHarmony camera host (1x/0.5x/front + face tap)
  fp_bridge/              Egis optical fingerprint bridge + qseecomd launcher
  iam/                    REE user_auth 3.0, pin_auth 2.1, fingerprint_auth 2.0, face_auth 2.0 (live preview + strict front-only)
  remoteproc/ sensors/ bluetooth/ gnss/ nfc/ huks/ dcm/ usb/ oobe/ idle/ stubs/
  ancod/ ancolauncher/    experimental Android 15 container daemon & HarmonyOS launcher (WIP)
build/                  rebuild scripts for kernel, Mesa, OHOS VDIs/HDIs, Face/FP HDIs, static helpers
tools/                  erofs-utils fetcher + docs/PATCHES.md generator
docs/                   PATCHES.md, ARCHITECTURE.md, BUILDING.md, TROUBLESHOOTING.md
```

See [docs/PATCHES.md](docs/PATCHES.md) for every patch's details, [docs/BUILDING.md](docs/BUILDING.md) to rebuild binaries from source, and [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) for log collection and recovery steps.

---

## Credits & Licenses

- Forked from [tsryzenstech/hmos2sweet](https://github.com/tsryzenstech/hmos2sweet) (HarmonyOS 5 for Redmi Note 10 Pro).
- Ported & maintained for Moto G84 5G (`bangkk`) by **ari :3** (`@aripawzz`) with **Gemini**.
- Scripts & custom HarmonyOS HALs: **Apache-2.0**; kernel patches & `hmos-preinit`: **GPL-2.0**; Mesa patches: **MIT**; tinyalsa & linux-msm: **BSD-3-Clause**; sqlite: **public domain**; bundled TWRP ramdisk: **GPL-3.0** (TeamWin Recovery Project). See [NOTICE.md](NOTICE.md).
- HarmonyOS, Huawei, and Motorola are trademarks of their respective owners. This project is not affiliated with any of them.
