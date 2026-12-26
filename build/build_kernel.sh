#!/bin/bash
# Kernel: LineageOS android_kernel_motorola_sm6375 (lineage-24.0) + OpenHarmony 5.4 patches.
# Output: prebuilt/kernel/{Image,bangkk.dtb,dtbo.img} + prebuilt/modules/*.ko
set -e
. "$(dirname "$0")/env.sh"
if [ ! -d "$BANGKK_KERNEL/.git" ]; then
  git clone --depth 1 https://github.com/LineageOS/android_kernel_motorola_sm6375 "$BANGKK_KERNEL"
fi
python3 "$REPO/src/kernel/apply_ohos_5_4.py" "$BANGKK_KERNEL"
cd "$BANGKK_KERNEL"
M="O=out ARCH=arm64 LLVM=1 LLVM_IAS=1 CC=clang CLANG_TRIPLE=aarch64-linux-gnu- CROSS_COMPILE=aarch64-linux-gnu- CROSS_COMPILE_ARM32=arm-linux-gnueabi-"
make $M vendor/holi-qgki_defconfig vendor/ext_config/lineage_moto-holi.config vendor/ext_config/moto-holi-bangkk.config vendor/ohos.config
make $M -j"$(nproc)" Image dtbs modules
rm -rf "$WORK/kmod_stage"
make $M INSTALL_MOD_PATH="$WORK/kmod_stage" INSTALL_MOD_STRIP=1 modules_install
B=out/arch/arm64/boot
mkdir -p "$REPO/prebuilt/kernel" "$REPO/prebuilt/modules"
cp "$B/Image" "$REPO/prebuilt/kernel/Image"
cp "$B/dts/vendor/qcom/blair-moto-bangkk-base.dtb" "$REPO/prebuilt/kernel/bangkk.dtb"
python3 "$REPO/build/mkdtboimg.py" "$REPO/prebuilt/kernel/dtbo.img" 4096 "$B/dts/vendor/qcom/blair-bangkk-evb1-overlay.dtbo"
find "$WORK/kmod_stage/lib/modules" -name '*.ko' -exec cp {} "$REPO/prebuilt/modules/" \;
cp "$WORK/kmod_stage/lib/modules"/*/modules.dep "$REPO/prebuilt/modules/" 2>/dev/null || true
echo "kernel -> prebuilt/kernel + prebuilt/modules"
