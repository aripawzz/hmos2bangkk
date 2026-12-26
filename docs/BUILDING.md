# Rebuilding the binaries

`hmos2bangkk.py` uses the binaries already built in `prebuilt/` and `patches/*/files/`. Rebuilding them is only
needed if you change the sources in `src/`. All scripts are in `build/` and read their settings from
`build/env.sh`.

| Script | Produces | Needs |
|---|---|---|
| `build_kernel.sh` | `prebuilt/kernel/{Image,bangkk.dtb,dtbo.img}` and `prebuilt/modules/*.ko` | clang/lld 15+, `aarch64-linux-gnu-` and `arm-linux-gnueabi-` binutils |
| `build_static.sh` | `prebuilt/ramdisk/init` (`hmos-preinit`, static with `libz.a` for bundled TWRP), `sweet-rproc`, qrtr/rmtfs/tqftpserv/pd-mapper, `sweet-oobedone`, `sqlite3`, `CameraDaemon` placeholder | `aarch64-linux-gnu-gcc` (static glibc + static `libz.a`) |
| `fetch_oh_sources.sh` | OpenHarmony 5.1 sources (HDI/HDF headers, HUKS, OpenSSL) | git |
| `make_sysroot.sh <work>` | HarmonyOS sysroot for `ohos-clang` | an `hmos2bangkk` `work` folder (`ota/system.img`, `ota/vendor.img`) |
| `build_ohos.sh` | composer + allocator, audio, user_auth, HUKS, sensors, RIL, GNSS | clang/lld, llvm-strip, sysroot, OH sources |
| `build_iam.sh` | OpenHarmony REE `user_auth` / `pin_auth` HDI services (patch 46, 2-face enrollment limit) | as above + hdi-gen output for user_auth/pin_auth |
| `build_camera_android.sh` | `cambridge` (bionic) + `sweetcam-launch` (static), patch 47 | clang/lld, AOSP headers in `$AOSP`, bionic runtime of a bangkk ROM in `$ANDROID_LIBS` + crt objects in `$ANDROID_CRT` |
| `build_fp.sh` | Under-display Egis optical fingerprint driver/stub/bridge (`patch 51`) | clang/lld, sysroot, OH sources |
| `build_face.sh` | Front-camera face unlock HDI/stub/algorithm (`patch 52`, SA `942` live preview) | clang/lld, sysroot, OH sources |
| `build_mesa.sh` | Mesa 26.1 (EGL/GLES + gallium freedreno + Turnip Vulkan ICD) | meson, ninja, python3-mako/yaml, `MESA_SRC` (Mesa 26.1-devel) |
| `build_all.sh <work>` | everything above | |

## Notes

- **`ohos-clang`** builds for `aarch64-linux-ohos` (OpenHarmony's musl). It uses libc++ with the `__h` ABI
  namespace, the same as HarmonyOS, so the binaries link against the phone's system libraries.
- **Sysroot**:
  - headers and crt objects come from `build/sysroot-base.tar.xz` (musl, libc++, Linux UAPI, libdrm, all open
    source);
  - the `.so` libraries to link against are copied from the OTA images, which is why `make_sysroot.sh` wants the
    `work` folder of a conversion.
- **Kernel**: Motorola SM6375 (`android_kernel_motorola_sm6375`, Linux `5.4.302-moto`), with OpenHarmony bring-up
  patches and loadable touch/vibrator/exFAT/charger modules in `prebuilt/modules/`. Note that `bangkk.dtb` must
  preserve the stock Motorola `vendor_boot` DTB (`323,929` bytes) so ABL boots reliably.
- **Bundled TWRP (`prebuilt/ramdisk/twrp.cpio.gz`)**: Packed inside `boot.img`'s ramdisk (not `vendor_boot.img`,
  whose `ramdisk_addr`/`dtb_addr` layout only allows `< 15 MiB` before overwriting the DTB). Contains the 12
  kernel-matched `.ko` modules auto-loaded on `early-init` for touch/vibrator/exFAT and clears one-shot
  `boot-recovery` BCB in `/dev/block/by-name/misc`.
- **Mesa**: `src/mesa/` patches Mesa 26.1-devel (`freedreno` on kgsl) for OpenHarmony EGL/GLES (`render_service`
  runs on OpenGL ES via `GpuApitype=0` with UCHE cache stability fixes) while keeping the Turnip Vulkan ICD
  available for Gallery thumbnails and compute.
- **Camera**: `src/camera/bridge/cambridge.c` is built for Android (bionic) with clang
  `--target=aarch64-linux-android33`, linked against Moto G84 5G bionic libraries; `src/camera/launcher` is a
  static glibc binary.

## Adding a patch

1. Create `patches/NN-name/patch.json` with:
   - `name`, `description`, `default`;
   - `requires` for dependencies;
   - the actions: `vendor_files` (`src`/`dst`/`mode`), `vendor_dirs`, `vendor_remove`, `system_remove`,
     `bangkk_blobs` (`from`/`to`, trailing `/` for folders), `markers`, `ueventd`;
   - `init`, with `jobs` and `services` in the HarmonyOS init cfg format.
2. Binaries go to `patches/NN-name/files/`, sources to `src/`.
3. To modify files taken from the OTA add a `hook.py` with an `apply(ctx)` function. `ctx` provides:
   - `ctx.vendor` and `ctx.system()`: EROFS trees with `read`/`write`/`add_file`/`remove`/`exists`;
   - `ctx.image_file(partition, path)` to read a file from an untouched image;
   - `ctx.save_removed()` to keep the removed files.
4. `python3 tools/gen_patch_docs.py` updates `docs/PATCHES.md`.

The numbers decide the order in which patches are applied and the order of the commands in the init cfg.
