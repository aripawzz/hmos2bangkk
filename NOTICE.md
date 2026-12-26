# Components and licenses

| Path | Origin | License |
|---|---|---|
| `hmos2bangkk.py`, `fetchfw.py`, `lib/`, `patches/*/patch.json`, `patches/*/hook.py`, `tools/`, `build/*.sh`, `flash/` | `hmos2bangkk` (forked from `tsryzenstech/hmos2sweet`) | Apache-2.0 |
| `src/kernel/patches`, `prebuilt/kernel`, `prebuilt/modules` | Motorola / LineageOS SM6375 Linux 5.4 kernel + OpenHarmony bring-up patches | GPL-2.0 |
| `src/preinit`, `prebuilt/ramdisk/init`, `prebuilt/tools/lpwrite` | `hmos2bangkk` / `hmos2sweet` (static `init` links zlib, zlib license) | GPL-2.0 |
| `prebuilt/ramdisk/twrp.cpio.gz` | Team Win Recovery Project (TWRP 3.7.1_12 for `bangkk`) + kernel-matched modules & BCB clear hook | GPL-3.0 |
| `src/display`, `patches/10-display/files` | derived from OpenHarmony `drivers_peripheral` (display) | Apache-2.0 |
| `src/display/hdi-gen` | headers generated from OpenHarmony HDI IDLs | Apache-2.0 |
| `src/audio/vdi` | OpenHarmony `drivers_peripheral` audio VDI headers | Apache-2.0 |
| `src/audio/sweet_audio_vdi.cpp`, `patches/31-audio/files` | `hmos2bangkk` / `hmos2sweet`, with tinyalsa (BSD-3-Clause) | Apache-2.0 |
| `src/huks`, `patches/21-huks-software/files` | OpenHarmony `security_huks`, OpenSSL 3 | Apache-2.0 |
| `src/iam`, `patches/46-pin-lock/files` | OpenHarmony `drivers_peripheral` `user_auth` / `pin_auth` (OpenHarmony-5.1.0-Release) | Apache-2.0 |
| `src/userauth`, `src/oobe`, `src/idle`, `src/remoteproc/sweet-rproc.c` | `hmos2bangkk` / `hmos2sweet` | Apache-2.0 |
| `src/ril`, `src/gnss`, `patches/42-ril`, `patches/44-gnss` | `hmos2bangkk` / `hmos2sweet` (interfaces from OpenHarmony `telephony_ril_adapter` / `drivers_peripheral`) | Apache-2.0 |
| `src/camera`, `patches/47-camera` | `hmos2bangkk` / `hmos2sweet` (headers from AOSP bionic/libhardware/system_media: Apache-2.0) | Apache-2.0 |
| `src/fingerprint`, `patches/51-fingerprint`, `src/face`, `patches/52-face` | `hmos2bangkk` (OpenHarmony `drivers_peripheral` biometric HDI interfaces) | Apache-2.0 |
| `src/remoteproc/patches`, `patches/30-remoteproc/files` | linux-msm `qrtr`, `rmtfs`, `tqftpserv`, `pd-mapper` | BSD-3-Clause |
| `src/mesa`, `patches/11-gpu-mesa/files` | Mesa 3D (freedreno + Turnip) | MIT |
| `src/sensors/compat`, `src/sensors/sweet_fastrpc.c`, `patches/34-sensors-pd/files` | linux-msm `hexagonrpc` + shim for the downstream `adsprpc` driver | GPL-3.0 |
| `src/sensors/sweet_sensors_vdi.cpp`, `patches/39-sensors-hal/files` | `hmos2bangkk` / `hmos2sweet` | Apache-2.0 |
| `src/sensors/vdi` | OpenHarmony `drivers_peripheral` sensors VDI headers | Apache-2.0 |
| `src/bluetooth`, `patches/35-bluetooth/files` | `hmos2bangkk` / `hmos2sweet` (Qualcomm WCN sequence as in Linux `btqca`/`hci_qca`) | Apache-2.0 |
| `patches/50-remove-setup-wizard/files`, `patches/60-debug-tools/files` | sqlite | public domain |
| `build/sysroot-base.tar.xz` | musl (MIT), LLVM libc++ (Apache-2.0 with LLVM exception), Linux UAPI (GPL-2.0 WITH Linux-syscall-note), libdrm (MIT) | various |
| `tools/bin` (downloaded) | `sekaiacg/erofs-utils` | GPL-2.0 / Apache-2.0 |

No Huawei or Motorola proprietary ROM image or vendor library is redistributed in this repository:
`hmos2bangkk.py` extracts required files from packages the user provides at conversion time, and `fetchfw.py`
only downloads from Huawei's public update CDN on the user's request.
