#!/bin/sh
# Rebuild the 32-bit MTK OMX userspace shim + HAL service with the NDK.
#
# Not a Soong/AOSP build: this is the standalone recipe reconstructed from
# docs/OMX-HW-2026-12-12.md + docs/CODEC-OMX-2026-12-14.md and the sources in
# device/nikel/omx/src/.  It produces:
#   device/nikel/omx/build/libmtkomx_shim.so                       (LD_PRELOAD shim)
#   device/nikel/omx/build/android.hardware.media.omx@1.0-service  (32-bit HAL)
#
# The service is built against the GSI's 32-bit platform ABI: VNDK v34 arm
# headers + the device's /system/lib 32-bit closure (all libs are pulled into
# build/lib32 so the link is reproducible; they are LINK-TIME only, the binary's
# DT_NEEDED entries resolve from /system/lib and /vendor/lib at runtime).
# The shim is standalone: only liblog/libdl and the NDK's static libc++.
#
# NDK selection: ANDROID_NDK_HOME > r30 > r27c.  Both r27c and r30 produce a
# working binary; r30 is the default.
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
BUILD="$HERE/build"
GEN="$BUILD/gen"
OBJ="$BUILD/obj"
LIBS="$BUILD/lib32"

if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
else NDK=$ROOT/build-gpu/android-ndk-r27c; fi

HOST=$NDK/toolchains/llvm/prebuilt/linux-x86_64
CXX=$HOST/bin/armv7a-linux-androideabi35-clang++
CC=$HOST/bin/armv7a-linux-androideabi35-clang
STRIP=$HOST/bin/llvm-strip
SYS=$HOST/sysroot

V=$AOSP/prebuilts/vndk/v34/arm
for p in "$CXX" "$V/include/frameworks/native/libs/binder/include" \
         "$V/include/system/libhidl/transport/include" \
         "$V/include/generated-headers" "$AOSP/system/libfmq/include"; do
    [ -e "$p" ] || { echo "build-omx: missing $p" >&2; exit 1; }
done

mkdir -p "$BUILD" "$GEN" "$OBJ" "$LIBS"
echo "build-omx: NDK $NDK"

# --- 1. shim: attach against the preloaded libtb, static libc++ so the vendor
# namespace does not need libc++_shared.so --------------------------------
echo "build-omx: shim"
"$CXX" -shared -fPIC -fno-rtti -O2 -DANDROID -static-libstdc++ \
    -o "$BUILD/libmtkomx_shim.so" "$HERE/src/mtk_compat_shim.cpp" -llog -ldl

# --- 2. service: 32-bit AIDL/HIDL C++ against VNDK v34 arm headers ----------
# The GSI's 32-bit libc++.so uses the platform ABI namespace std::__1, not the
# NDK default std::__ndk1, so compile against the NDK libc++ headers with a
# patched __config_site.  (The service's C++ exception/networking paths also
# need the real C++ runtime symbols from the device libc++.so, so no
# -fno-exceptions here.)
GENINC=""
for d in $(find "$V/include/generated-headers" -type d -name gen | grep -v '/bionic/'); do
    GENINC="$GENINC -I $d"
done
INC="-I $V/include/frameworks/native/libs/binder/include
 -I $V/include/system/libhidl/transport/include
 -I $V/include/system/libhidl/base/include
 -I $V/include/system/libhwbinder/include
 -I $V/include/frameworks/av/media/libstagefright/omx/include
 -I $V/include/frameworks/av/media/libstagefright/xmlparser/include
 -I $V/include/frameworks/av/media/libstagefright/include
 -I $V/include/frameworks/av/media/libmedia/include
 -I $V/include/frameworks/av/media/libmediahelper/include
 -I $V/include/system/core/libutils/include
 -I $V/include/system/core/libcutils/include
 -I $V/include/system/libbase/include
 -I $AOSP/system/logging/liblog/include
 -I $V/include/frameworks/native/libs/ui/include
 -I $V/include/frameworks/native/libs/nativebase/include
 -I $V/include/frameworks/native/libs/arect/include
 -I $AOSP/system/libfmq/include
 -I $AOSP/system/libfmq/base"

sed 's/_LIBCPP_ABI_NAMESPACE __ndk1/_LIBCPP_ABI_NAMESPACE __1/' \
    "$SYS/usr/include/c++/v1/__config_site" > "$BUILD/libcxx-config/__config_site"

echo "build-omx: compile service"
"$CXX" --target=armv7a-linux-androideabi35 --sysroot="$SYS" -std=c++17 -O2 -fPIC \
    -DANDROID -nostdinc++ \
    -isystem "$BUILD/libcxx-config" -isystem "$SYS/usr/include/c++/v1" \
    $INC $GENINC -c "$HERE/src/mtk_omx_service.cpp" -o "$OBJ/mtk_omx_service.o"

# --- 3. link-time 32-bit platform closure ---------------------------------
for l in libstagefright_omx.so libstagefright_xmlparser.so \
         libstagefright_foundation.so android.hardware.media.omx@1.0.so \
         libhidlbase.so libhidltransport.so libutils.so libbinder.so \
         libbase.so libcutils.so liblog.so libui.so libc++.so \
         libstagefright_omx_utils.so libmedia_omx.so; do
    if [ ! -f "$LIBS/$l" ]; then
        adb pull "/system/lib/$l" "$LIBS/$l" >/dev/null
    fi
done

echo "build-omx: link service"
"$CXX" --target=armv7a-linux-androideabi35 --sysroot="$SYS" -fPIE -pie \
    -o "$BUILD/android.hardware.media.omx@1.0-service" \
    "$OBJ/mtk_omx_service.o" -L"$LIBS" -Wl,--allow-shlib-undefined \
    -lstagefright_omx -lstagefright_xmlparser -lstagefright_foundation \
    -l:android.hardware.media.omx@1.0.so -lhidlbase -lhidltransport \
    -lutils -lbinder -lbase -lcutils -llog -lui -ldl -lc -lm -lc++ -lc++abi

"$STRIP" --strip-unneeded "$BUILD/libmtkomx_shim.so" 2>/dev/null || true
echo "build-omx: done"
sha256sum "$BUILD/libmtkomx_shim.so" "$BUILD/android.hardware.media.omx@1.0-service"
