#!/bin/sh
# Build the torch-only nikel camera provider HAL (host-side only).
#
# The AIDL V1 camera interfaces are generated from the frozen AOSP API dumps
# and compiled into the executable with NDK r27c.  Linking the prebuilt VNDK
# V1 camera .so files directly is not possible here: they are compiled with
# the platform libc++ ABI (std::__1), while the NDK uses std::__ndk1.  The
# frozen AIDL sources keep the wire format identical to the V1 libraries.
#
# Only libcamera_metadata (a C API) and libbinder_ndk are taken from the
# VNDK/LLNDK prebuilts.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
# NDK selection: ANDROID_NDK_HOME > r30 > r27c fallback
if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
BUILD=${NIKEL_CAMERA_TORCH_BUILD:-"$ROOT/build-gpu/camera-torch"}
JOBS=${JOBS:-$(nproc)}

AIDL="$AOSP/prebuilts/build-tools/linux-x86/bin/aidl"
VNDK="$AOSP/prebuilts/vndk/v33/arm64"
VNDK_LIB="$VNDK/arch-arm64-armv8-a/shared/vndk-core"
BINDER_STUB="$VNDK/arch-arm64-armv8-a/shared/llndk-stub/libbinder_ndk.so"

H="$AOSP/hardware/interfaces"
COMMON2="$H/common/aidl/aidl_api/android.hardware.common/2"
FMQ1="$H/common/fmq/aidl/aidl_api/android.hardware.common.fmq/1"
GFX3="$H/graphics/common/aidl/aidl_api/android.hardware.graphics.common/3"
META1="$H/camera/metadata/aidl/aidl_api/android.hardware.camera.metadata/1"
CAMCOMMON1="$H/camera/common/aidl/aidl_api/android.hardware.camera.common/1"
CAMDEV1="$H/camera/device/aidl/aidl_api/android.hardware.camera.device/1"
CAMPROV1="$H/camera/provider/aidl/aidl_api/android.hardware.camera.provider/1"

BINDER_PLATFORM_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_platform"
BINDER_CPP_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_cpp"
CAMERA_METADATA_INCLUDE="$VNDK/include/system/media/camera/include"
CUTILS_INCLUDE="$VNDK/include/system/core/libcutils/include"
CAMERA_METADATA_IMPL_LIB="$VNDK_LIB/libcamera_metadata.so"

GEN="$BUILD/aidl-gen"

for path in "$AIDL" "$NDK" "$CAMERA_METADATA_IMPL_LIB" "$BINDER_STUB" \
            "$COMMON2" "$FMQ1" "$GFX3" "$META1" "$CAMCOMMON1" "$CAMDEV1" "$CAMPROV1" \
            "$BINDER_PLATFORM_INCLUDE" "$BINDER_CPP_INCLUDE" \
            "$CAMERA_METADATA_INCLUDE" "$CUTILS_INCLUDE"; do
    if [ ! -e "$path" ]; then
        echo "build-camera-torch: missing $path" >&2
        exit 1
    fi
done

echo "build-camera-torch: repository $ROOT"
echo "build-camera-torch: NDK        $NDK"
echo "build-camera-torch: AIDL       $AIDL"
echo "build-camera-torch: output     $BUILD"

rm -rf "$GEN" "$BUILD/cmake" "$BUILD/bundle"
mkdir -p "$GEN" "$BUILD/cmake" "$BUILD/bundle"

aidl_gen() {
    version=$1
    shift
    "$AIDL" --lang=ndk --structured --stability=vintf -v "$version" "$@"
}

echo "build-camera-torch: generating android.hardware.common v2"
aidl_gen 2 -I"$COMMON2" -h"$GEN" -o"$GEN" "$COMMON2"/android/hardware/common/*.aidl

echo "build-camera-torch: generating android.hardware.common.fmq v1"
aidl_gen 1 -I"$FMQ1" -I"$COMMON2" -h"$GEN" -o"$GEN" \
    "$FMQ1"/android/hardware/common/fmq/*.aidl

echo "build-camera-torch: generating android.hardware.graphics.common v3"
aidl_gen 3 -I"$GFX3" -I"$COMMON2" -h"$GEN" -o"$GEN" \
    "$GFX3"/android/hardware/graphics/common/*.aidl

echo "build-camera-torch: generating android.hardware.camera.metadata v1"
aidl_gen 1 -I"$META1" -h"$GEN" -o"$GEN" \
    "$META1"/android/hardware/camera/metadata/*.aidl

echo "build-camera-torch: generating android.hardware.camera.common v1"
aidl_gen 1 -I"$CAMCOMMON1" -h"$GEN" -o"$GEN" \
    "$CAMCOMMON1"/android/hardware/camera/common/*.aidl

echo "build-camera-torch: generating android.hardware.camera.device v1"
aidl_gen 1 -I"$CAMDEV1" -I"$CAMCOMMON1" -I"$META1" -I"$COMMON2" -I"$FMQ1" \
    -I"$GFX3" -h"$GEN" -o"$GEN" \
    "$CAMDEV1"/android/hardware/camera/device/*.aidl

echo "build-camera-torch: generating android.hardware.camera.provider v1"
aidl_gen 1 -I"$CAMPROV1" -I"$CAMDEV1" -I"$CAMCOMMON1" -I"$META1" -I"$GFX3" \
    -I"$COMMON2" -I"$FMQ1" -h"$GEN" -o"$GEN" \
    "$CAMPROV1"/android/hardware/camera/provider/*.aidl

cmake -S "$SCRIPT_DIR" -B "$BUILD/cmake" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-35 \
    -DANDROID_STL=c++_static \
    -DNIKEL_AIDL_GEN="$GEN" \
    -DNIKEL_CAMERA_METADATA_IMPL_LIB="$CAMERA_METADATA_IMPL_LIB" \
    -DNIKEL_BINDER_NDK="$BINDER_STUB" \
    -DNIKEL_BINDER_PLATFORM_INCLUDE="$BINDER_PLATFORM_INCLUDE" \
    -DNIKEL_BINDER_CPP_INCLUDE="$BINDER_CPP_INCLUDE" \
    -DNIKEL_CAMERA_METADATA_INCLUDE="$CAMERA_METADATA_INCLUDE" \
    -DNIKEL_CUTILS_INCLUDE="$CUTILS_INCLUDE"

cmake --build "$BUILD/cmake" -j "$JOBS"

OUT="$BUILD/bundle"
mkdir -p "$OUT/vendor/bin/hw" "$OUT/vendor/lib64" \
         "$OUT/vendor/etc/init" "$OUT/vendor/etc/vintf/manifest" \
         "$OUT/vendor/etc/permissions"

cp "$BUILD/cmake/android.hardware.camera.provider-service.nikel" \
   "$OUT/vendor/bin/hw/android.hardware.camera.provider-service.nikel"
cp "$SCRIPT_DIR/rc/android.hardware.camera.provider-service.nikel.rc" \
   "$OUT/vendor/etc/init/android.hardware.camera.provider-service.nikel.rc"
cp "$SCRIPT_DIR/vintf/android.hardware.camera.provider-service.nikel.xml" \
   "$OUT/vendor/etc/vintf/manifest/android.hardware.camera.provider-service.nikel.xml"
cp "$SCRIPT_DIR/permissions/android.hardware.camera.flash.xml" \
   "$OUT/vendor/etc/permissions/android.hardware.camera.flash.xml"
cp "$CAMERA_METADATA_IMPL_LIB" "$OUT/vendor/lib64/"

STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
if [ -x "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$OUT/vendor/bin/hw/android.hardware.camera.provider-service.nikel"
fi

chmod 755 "$OUT/vendor/bin/hw/android.hardware.camera.provider-service.nikel"
chmod 644 "$OUT/vendor/lib64/"*.so

echo
echo "build-camera-torch: done"
find "$OUT" -type f -printf '%10s  %p\n' | sort -k2
