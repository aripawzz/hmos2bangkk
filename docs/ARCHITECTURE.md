# How the port works

## Starting point

- **Donor**: Huawei Pura 70 (Kirin 9010), HarmonyOS NEXT 5.1 = OpenHarmony 5.0/5.1 + Huawei services.
- **Target**: Motorola Moto G84 5G *bangkk* (Snapdragon 695 / SM6375, Adreno 619, WCN3988, SM6375 audio +
  2× Awinic `aw87xxx`, pOLED 1080×2400 120 Hz panel, Egis under-display optical fingerprint sensor, dual SIM).
- **Upstream base**: Forked from [tsryzenstech/hmos2sweet](https://github.com/tsryzenstech/hmos2sweet) and
  extensively adapted for Moto G84 5G (`bangkk`) hardware, boot header v3, and full daily-driver features.

The HarmonyOS userspace (`system`, `sys_prod`, `chip_prod`, `cust`, `patch`) runs almost untouched. Everything
that talks to Kirin hardware lives in `/vendor` and is replaced or neutralised by the patches.

## Boot & Bundled TWRP Recovery

Motorola `bangkk` uses **boot header v3** (`boot_a` + `vendor_boot_a`) with **no separate `recovery` partition**:
ABL always loads `boot_a` + `vendor_boot_a` and differentiates normal, charger, and recovery boots via kernel
command line (`androidboot.force_normal_boot=1`, `androidboot.mode=charger`, or `androidboot.mode=recovery`).

Because `vendor_boot` v3 only leaves `15 MiB` between `ramdisk_addr` (`0x01000000`) and `dtb_addr`
(`0x01f00000`), TWRP cannot live inside `vendor_boot`. Instead, `prebuilt/ramdisk/twrp.cpio.gz` (`26.3 MiB`) is
bundled directly inside `boot.img`'s ramdisk while `vendor_boot.img` stays clean (`328 KB`, stock DTB):

```
Motorola ABL ─► boot_a (v3) + vendor_boot_a (v3, stock bangkk DTB)
                  ├─ SM6375 5.4.302 kernel + OpenHarmony patches
                  ├─ HarmonyOS ramdisk + /twrp.cpio.gz + /init = hmos-preinit (static + libz)
                  │
hmos-preinit (src/preinit/preinit.c)
  ├─ Recovery boot (androidboot.mode=recovery or force_normal_boot=1 absent):
  │    extracts /twrp.cpio.gz into a 512 MiB tmpfs (/twrp_root) in ~0.43 s,
  │    swaps root (MS_MOVE + chroot) and execs TWRP /init.
  │    TWRP early-init auto-insmods 12 kernel-matched .ko modules (fts_ts touch,
  │    vibrator, charger, exfat) and clears one-shot boot-recovery BCB in misc.
  ├─ Off-mode charger (androidboot.mode=charger):
  │    unlinks /twrp.cpio.gz, runs minimal off-mode charging loop with real battery %.
  └─ Normal HarmonyOS boot:
       1. unlinks /twrp.cpio.gz immediately (zero runtime RAM overhead)
       2. reads LP metadata of super and creates dm-linear devices for logical partitions
       3. writes /etc/fstab.required (system, vendor, sys_prod, chip_prod, cust, patch → dm-N, erofs)
       4. mounts log partition and starts logger
       5. exec /bin/init_early (HarmonyOS's own init)
HarmonyOS init
  ├─ /vendor/etc/fstab.bangkk: data f2fs, cache/log, dsp
  └─ /vendor/etc/init/hmos2sweet.cfg: commands and services of the selected patches
```

## Display, GPU & Gallery

- **Composer** (`src/display/composer`, OpenHarmony VDI): atomic DRM/KMS on SM6375 SDE.
  - Uses only the DSI connector (ignores virtual writeback).
  - Supports 10-bit `DRM_FORMAT_ABGR2101010` scanout (required so HarmonyOS Gallery opens photos properly),
    hardware planes, vblank/vsync, DPMS + sysfs backlight, and 120 Hz / virtual 60 Hz modes.
  - Strictly transfers release fence ownership (`Move()`) once per frame to avoid stalls or black wakeups.
- **Allocator** (`src/display/buffer`): dma-buf buffers through DRM dumb buffers, YUV/10-bit formats.
- **Mesa 26.1** (`src/mesa`, patch `11-gpu-mesa`): freedreno on kgsl for Adreno 619.
  - `render_service` runs on **OpenGL ES** (`persist.sys.graphic.GpuApitype=0`) with UCHE cache stability fixes
    for smooth, stutter-free animations and zero black-box rendering artifacts.
  - The Turnip Vulkan ICD (`libvulkan_freedreno.so` + `freedreno_icd.json`) is kept installed for Gallery
    thumbnails and Vulkan compute workloads.
  - Gallery compatibility hooks disable Kirin hardware decode (`hardwaredecode.enabled=false` in `codec.para`)
    and HDR picture pipeline (`hdr_picture_support=false` in `hw_defaults.para`).

## No iTrustee TEE, Lock Screen & Biometrics

Moto G84 5G has no Huawei iTrustee TEE:

- **HUKS** (`patches/21-huks-software`): OpenHarmony HUKS core backed by OpenSSL 3 with a software root key.
- **PIN / Password / UserAuth** (`patches/46-pin-lock`): OpenHarmony REE `user_auth` 3.0 / `pin_auth` 2.1 HDI
  services storing salted hashes under `/data/service/el1/public/{userauth,pinauth}`, configured with a 2-face
  enrollment limit.
- **Under-Display Optical Fingerprint** (`patches/51-fingerprint`): Custom Egis optical fingerprint HDI driver,
  stub, and algorithm bridged to Qualcomm QSEE (`qseecomd-launch` + `fp-bridge-launch`) with HBM spotlight
  control for enrollment and lockscreen unlock.
- **Face Unlock** (`patches/52-face`): Front-camera (`lcam002`) face recognition HDI + `FaceAuthService` SA `942`
  providing live enrollment camera preview, strict front-only recognition thresholds, and up to 2 enrolled faces.

## Qualcomm Coprocessors, Audio & Sensors

- **Remoteproc** (`patches/30-remoteproc`): `qrtr-ns`, `rmtfs`, `tqftpserv`, `pd-mapper`, and `sweet-rproc`
  boot ADSP and modem, bring up `wlan0`, expose ALSA nodes, and configure `rmnet_ipa0` + `rmnet_data0..3`.
- **Audio** (`patches/31-audio`, `src/audio/sweet_audio_vdi.cpp`): tinyalsa VDI driving SM6375
  `holi-9370_aw87xxx-snd-card` and dual Awinic `aw87xxx` amps, with `MultiMedia5=9` + `VoiceMMode1/2` hostless
  PCM paths for working in-call voice audio and ringing.
- **Sensors** (`patches/34-sensors-pd`, `patches/39-sensors-hal`): `hexagonrpcd` serves the ADSP sensors domain
  so ADSP doesn't watchdog-reset, and `libhdi_sensor_impl.z.so` talks to QMI SSC over QRTR.

## Telephony (Dual SIM, DDS Switching, Calls & SMS)

- **RIL** (`src/ril`, patch `42-ril`): replaces Huawei's Balong `libril_msgtransfer.z.so` with a QMI-over-QRTR
  OpenHarmony 5.1 RIL (`DMS`, `UIM`, `NAS`, `VOICE`, `WMS`, `WDS`/`WDA`, `DSD`).
- **Dual SIM & Mobile Data Switching**: Implements the 3-phase `SetRadioProtocol` handshake plus `QMI DSD` DDS
  switching (`0x004E`) in `ril_sim.cpp` and `ril_data.cpp`.
- **Per-Slot Signal & Registration**: Uses modern `QMI_NAS_GET_SYSTEM_INFO` (`0x004D`) and `NAS_SYSTEM_INFO_IND`
  (`0x004E`) instead of legacy `NAS_GET_SERVING_SYSTEM` (`0x0024`, which ignores `NAS_BIND_SUBSCRIPTION` on
  SM6375), so both SIM 1 and SIM 2 report accurate registration, signal bars, and operator names independently.
- **VoLTE / IMS**: Present in `ril_ims.cpp` as experimental code, currently **non-functional / halted**;
  calls use CS fallback while data runs on LTE.

## Camera

- **CamX Bridge** (`src/camera`, patch `47-camera`):
  - `sweetcam-launch` spawns a minimal Android mount namespace and property area to run `cambridge`.
  - `cambridge` (bionic) drives Qualcomm CamX (`camera.qcom.so`) and gralloc, exposing Moto G84 5G's rear main
    (`1x`), rear ultrawide (`0.5x`), and front (`lcam002`) cameras over a Unix socket (`sweetcam_proto.h`).
  - `sweet_camera_host` (musl, OpenHarmony Camera HDI) bridges frames into HarmonyOS `BufferProducer` streams
    for both the Camera app and Face Unlock live preview.

## Power, Battery, USB, Thermal & Mounts

- **Battery**: Live battery percentage and charging state update dynamically in both HarmonyOS and off-mode
  charging.
- **Thermal** (`patches/36-thermal`): Reads real SM6375 thermal zones with safe throttling/shutdown thresholds.
- **USB** (`patches/38-usb`): Configures `dwc3` USB gadget for `hdc` and MTP file transfer.
- **Pre-init bind mounts**: All replacement files mounted over `/system` or `/sys_prod` run in `pre-init` before
  HarmonyOS `mksandbox` creates private mount namespaces for services.
