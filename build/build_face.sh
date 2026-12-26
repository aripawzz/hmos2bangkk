#!/bin/bash
set -e
. "$(dirname "$0")/env.sh"
S=$REPO/src/iam
P=$REPO/patches/47-face
B=$WORK/face_hdi
mkdir -p "$B" "$P/files/lib64"
O=${OH_SRC}
GEN=$O/gen/face
rm -rf "$B/ossl_inc" && mkdir -p "$B/ossl_inc/openssl"
cp -sf /usr/include/openssl/*.h "$B/ossl_inc/openssl/"
cp -sf /usr/include/x86_64-linux-gnu/openssl/*.h "$B/ossl_inc/openssl/" 2>/dev/null || true
OSSL="$B/ossl_inc"
IAMLIBS=$WORK/iam_libs
PA=$S/pin_auth/hdi_service

INC="-I$S/compat -I$REPO/src/camera/include \
 -I$O/hdf_core/interfaces/inner_api/hdi -I$O/hdf_core/interfaces/inner_api/hdi/base \
 -I$O/hdf_core/interfaces/inner_api/ipc -I$O/hdf_core/interfaces/inner_api/core -I$O/hdf_core/interfaces/inner_api/utils \
 -I$O/hdf_core/interfaces/inner_api/osal/shared -I$O/hdf_core/interfaces/inner_api/osal/uhdf \
 -I$O/communication_ipc/interfaces/innerkits/ipc_core/include -I$O/commonlibrary_c_utils/base/include \
 -I$O/hiviewdfx_hilog/interfaces/native/innerkits/include -I$O/third_party_bounds_checking_function/include \
 -I$O/graphic_graphic_surface/interfaces/inner_api/surface -I$O/graphic_graphic_surface/interfaces/inner_api/utils \
 -I$O/graphic_graphic_surface/interfaces/inner_api/common \
 -I$OSSL -I$GEN -I$GEN/face_auth -I$PA/adaptor/inc -I$PA/common/inc -I$PA/database/inc -I$PA/main/inc \
 -I$S/pin_auth/common/logs -I$S/pin_auth/common/utils"

CFL="-O2 -fPIC -Wno-everything -D__OHOS__"
OBJS=()
for f in adaptor/src/adaptor_algorithm.c adaptor/src/adaptor_memory.c adaptor/src/adaptor_time.c \
         adaptor/src/buffer.c common/src/attribute.c common/src/c_array.c main/src/executor_func_common.c; do
  o="$B/$(echo "$f" | tr / _).o"
  ohos-clang $CFL -std=gnu11 $INC -c "$PA/$f" -o "$o"
  OBJS+=("$o")
done

ohos-clang++ -O2 -fPIC -std=c++17 -fno-rtti -Wall -Wextra -Werror -Wno-deprecated-declarations -D__OHOS__ $INC \
  -c "$S/face_auth/face_auth_service.cpp" -o "$B/face_auth_service.o"
OBJS+=("$B/face_auth_service.o")

LIBS="-L$IAMLIBS -lhilog -lutils.z -lipc_single.z -lhdi.z -lhdf_utils.z -lsec_shared.z -lcrypto_openssl.z -lbegetutil.z -lface_auth_stub_2.0.z -lbuffer_producer_sequenceable_1.0.z -lsurface.z -lc++ -lc"
ohos-clang++ -shared -o "$B/libface_auth_interface_service_2.0.z.so" "${OBJS[@]}" \
  -Wl,-soname,libface_auth_interface_service_2.0.z.so $LIBS

llvm-strip "$B/libface_auth_interface_service_2.0.z.so"
cp "$B/libface_auth_interface_service_2.0.z.so" "$P/files/lib64/"
ls -la "$P/files/lib64/libface_auth_interface_service_2.0.z.so"
"$REPO/build/check_syms.sh" "$P/files/lib64/libface_auth_interface_service_2.0.z.so" "$P/files/lib64" "$IAMLIBS" | tail -n 5
