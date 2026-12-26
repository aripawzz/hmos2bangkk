# Known issues, flashing notes, and logs

## Flashing notes (Moto G84 5G / `bangkk`)

- **Do NOT use `fastbootd`** on HarmonyOS. Use the bundled TWRP recovery instead (`hdc shell reboot recovery`,
  `fastboot reboot recovery`, or **Volume Down → Recovery Mode** from the bootloader).
- Inside TWRP, flash `vendor.img` (or other logical partitions in `super`) via `lpwrite` or directly to
  `/dev/block/mapper/vendor` (**without** `_a`). Always confirm it is a real block device first:
  ```sh
  adb shell "test -b /dev/block/mapper/vendor && echo BLOCK_OK"
  ```
  Writing to `/dev/block/mapper/vendor_a` when it does not exist creates a regular file in `tmpfs` and silently
  leaves the real partition untouched!
- Flash `boot.img`, `vendor_boot.img`, and `dtbo.img` in bootloader fastboot:
  ```sh
  fastboot flash boot_a boot.img
  fastboot flash vendor_boot_a vendor_boot.img
  fastboot flash dtbo_a dtbo.img
  ```
- **Rebooting out of TWRP**: The bundled TWRP automatically clears one-shot `boot-recovery` BCB in
  `/dev/block/by-name/misc` on early-init, so `adb reboot` or TWRP's **Reboot → System** returns cleanly to
  HarmonyOS.

## Reading the logs

Every boot leaves logs in `/log/hmos` on HarmonyOS (or pull via `hdc shell` / bundled TWRP):

| File | Content |
|---|---|
| `kmsg-N.log` | kernel log |
| `boot-N/hilog-stream-*.txt` | hilog |
| `snapN-*.txt` | processes, threads, services, mounts, parameters, GPU/display state |
| `screen-*.jpeg` | screenshots |

HarmonyOS's own logs are in `/data/log` (hilog, faultlog). `pstore/` holds the last kernel messages before a
reboot. Run `flash/get_logs.bat` / `flash/get_logs.sh` from TWRP to pull everything.

Useful lines in kmsg:

- `hmos-preinit:`: logical partition mapping, recovery/TWRP extraction, off-mode charging;
- `sweet-rproc:`: firmware partition, ADSP, modem, `wlan0`, sound card, mobile data;
- `sweet-oobedone:`: setup keys written into the settings database;
- `sweet-sensors:`: sensors HAL (SSC service found, SUID of every sensor, errors);
- `cambridge:` / `sweetcam-launch:`: camera bridge (1x, 0.5x ultrawide, front).

Useful hilog tags:

- `SWEET_AUDIO`: audio HAL (`VoiceMMode1/2`, speaker/earpiece/headset routing);
- `SWEET_RIL` / `Hril` / `CoreService`: Dual SIM QMI RIL, DDS switching, signal & calls;
- `composer_host`: DRM/KMS display composer (10-bit ABGR2101010 scanout, 120 Hz);
- `USER_AUTH_HDI`, `PIN_AUTH_HDI`, `USER_AUTH_SA`, `FACE_AUTH`, `FP_AUTH`: lock screen & biometrics.

## Known issues & limitations

| Symptom / Feature | Status |
|---|---|
| **VoLTE / IMS** | **Not working** (development halted). CS voice calls (2G/3G fallback), SMS, and 4G/LTE mobile data work normally on both SIM slots with live DDS switching. |
| **Android 15 Container (`anco` / `ancolauncher`)** | **Incomplete / experimental**. Container boots and accepts touch, but the live display surface currently renders black inside the launcher feed. |
| **Camera & Fingerprint proprietary runtimes** | The camera bridge (`sweetcam-launch`) and fingerprint bridge (`qseecomd-launch` / `fp-bridge-launch`) expect Motorola/Qualcomm Android userspace runtimes staged under `/data/local/tmp/sweetcam_android` and `/data/local/tmp/fp_test` (not redistributed in this repo due to licensing). |
| **Bluetooth / GPS / NFC** | Patches are included (`35-bluetooth`, `44-gnss`, `45-nfc`), but some edge cases remain lightly tested compared to core telephony/WiFi/audio/biometrics. |
| **ADSP restarting every ~40 s** (`sensor_process ... USER-PD DOG`) | Needs patch `34-sensors-pd` (`hexagonrpcd`); check `hexagonrpcd` and `adsprpc` in kmsg. |
| **Spontaneous reboots** | Pull logs right after via TWRP `get_logs`: check `pstore/` and the previous `kmsg` for `crashed`, `critical`, `subsys-restart`, or `Kernel panic`. Patch `15-no-crash-reboot` disables critical-service crash reboots. |
| **Gallery thumbnails missing or black boxes** | Make sure `persist.sys.graphic.GpuApitype=0` (OpenGL ES for `render_service`), Turnip ICD (`freedreno_icd.json` + `libvulkan_freedreno.so`) is intact for thumbnails, `hardwaredecode.enabled=false` is in `codec.para`, and `hdr_picture_support=false` is in `hw_defaults.para`. |
| **SIM 2 shows no signal after data switch** | Fixed in v1.0 (`ril_network.cpp` switched from legacy `QMI_NAS_GET_SERVING_SYSTEM` `0x0024` to `QMI_NAS_GET_SYSTEM_INFO` `0x004D`). |
| **HEVC video above 1920 px** | Limit in HarmonyOS's media service (`40-hevc-4k-experimental` is off by default and does not lift it yet). |
| **`hdc` does not see the phone** | Enable Developer Options and USB debugging; check `dwc3` / `configfs` in kmsg. |
| **Setup stuck on WiFi screen** | Enable `--no-setup-wizard` (`50-remove-setup-wizard`) when building. |

## Black screen

- **Black from the start (fails to even reach kernel)**: Verify `vendor_boot_a` has the stock `bangkk` DTB
  (`323,929` bytes) and `vendor_ramdisk` is tiny (`< 15 MiB` gap between `ramdisk_addr=0x01000000` and
  `dtb_addr=0x01f00000`). Bundled TWRP must live inside `boot.img`'s ramdisk, never `vendor_boot.img`.
- **Black after the boot animation**: If SceneBoard restarts in a loop with
  `GetDefaultDisplaySync: Get display info failed`, check `composer_host` in hilog and confirm only the DSI
  connector (display id 0) is active.

## Going back to Android

Boot into bootloader fastboot and flash a stock Motorola Moto G84 5G (`bangkk`) firmware package or custom ROM
via fastboot/TWRP to restore Android's partitions and `super` layout.
