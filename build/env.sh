# Settings for the hmos2bangkk build scripts.
REPO=$(cd "$(dirname "${BASH_SOURCE:-$0}")/.." && pwd)
: "${WORK:=$HOME/hmos2bangkk-work}"
: "${BANGKK_KERNEL:=$WORK/android_kernel_motorola_sm6375}"
: "${OH_SRC:=$WORK/openharmony}"
: "${SYSROOT:=$WORK/sysroot}"
: "${MESA_SRC:=$WORK/mesa}"
export REPO WORK BANGKK_KERNEL OH_SRC SYSROOT MESA_SRC
export PATH="$REPO/build:$PATH"
mkdir -p "$WORK"
