#!/bin/sh
# Build the nikel composer3 AIDL HAL (host-side only) and package the vendor
# pieces.  Nothing here touches a device.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
# NDK selection: ANDROID_NDK_HOME > r30 > r27c fallback
if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
COMPOSER_API=${COMPOSER_API:-v4}
case "$COMPOSER_API" in
    v4) DEFAULT_BUILD="$ROOT/build-gpu/composer3" ;;
    v3) DEFAULT_BUILD="$ROOT/build-gpu/composer3-v3" ;;
    *)
        echo "build-composer: COMPOSER_API must be v3 or v4 (got '$COMPOSER_API')" >&2
        exit 2
        ;;
esac
BUILD=${NIKEL_COMPOSER_BUILD:-"$DEFAULT_BUILD"}
JOBS=${JOBS:-$(nproc)}

AIDL="$AOSP/prebuilts/build-tools/linux-x86/bin/aidl"
COMPOSER_AIDL="$AOSP/hardware/interfaces/graphics/composer/aidl"
GRAPHICS_COMMON_AIDL="$AOSP/hardware/interfaces/graphics/common/aidl"
COMMON_AIDL="$AOSP/hardware/interfaces/common/aidl"
DRM_COMMON_AIDL="$AOSP/hardware/interfaces/drm/common/aidl"
BINDER_PLATFORM_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_platform"
BINDER_CPP_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_cpp"
BINDER_NDK="$AOSP/prebuilts/vndk/v34/arm64/arch-arm64-armv8-a/shared/llndk-stub/libbinder_ndk.so"

if [ "$COMPOSER_API" = v3 ]; then
    COMPOSER_SRC_DIR="$COMPOSER_AIDL/aidl_api/android.hardware.graphics.composer3/3"
    COMPOSER_VERSION=3
    COMPOSER_V3_FLAG="-DNIKEL_COMPOSER_AIDL_V3=ON"
else
    COMPOSER_SRC_DIR="$COMPOSER_AIDL"
    COMPOSER_VERSION=4
    COMPOSER_V3_FLAG=""
fi

GEN="$BUILD/aidl-gen"
CMAKE_BUILD="$BUILD/cmake"
OUT="$BUILD/bundle"

for path in "$AIDL" "$NDK" "$COMPOSER_SRC_DIR" "$GRAPHICS_COMMON_AIDL" "$COMMON_AIDL" \
            "$DRM_COMMON_AIDL" "$BINDER_PLATFORM_INCLUDE" "$BINDER_CPP_INCLUDE" "$BINDER_NDK"; do
    if [ ! -e "$path" ]; then
        echo "build-composer: missing $path" >&2
        exit 1
    fi
done

echo "build-composer: API         $COMPOSER_API (composer3 v$COMPOSER_VERSION)"
echo "build-composer: repository  $ROOT"
echo "build-composer: NDK         $NDK"
echo "build-composer: AIDL        $AIDL"
echo "build-composer: output      $BUILD"

rm -rf "$GEN" "$CMAKE_BUILD" "$OUT"
mkdir -p "$GEN" "$CMAKE_BUILD"

# composer3 v4 is the AOSP "current" API; v3 is the frozen API used by the
# GSI's 202404 compatibility matrix.  The v4-only client methods are compiled
# out with NIKEL_COMPOSER_AIDL_V3.
COMMON_VERSION=2
GRAPHICS_COMMON_VERSION=6
DRM_COMMON_VERSION=1

aidl_gen() {
    version=$1
    shift
    "$AIDL" --lang=ndk --structured --stability=vintf -v "$version" "$@"
}

echo "build-composer: generating android.hardware.common v$COMMON_VERSION"
aidl_gen "$COMMON_VERSION" \
    -I"$COMMON_AIDL" \
    -h"$GEN" -o"$GEN" \
    "$COMMON_AIDL"/android/hardware/common/*.aidl

echo "build-composer: generating android.hardware.graphics.common v$GRAPHICS_COMMON_VERSION"
aidl_gen "$GRAPHICS_COMMON_VERSION" \
    -I"$GRAPHICS_COMMON_AIDL" -I"$COMMON_AIDL" -I"$GEN" \
    -h"$GEN" -o"$GEN" \
    "$GRAPHICS_COMMON_AIDL"/android/hardware/graphics/common/*.aidl

echo "build-composer: generating android.hardware.drm.common v$DRM_COMMON_VERSION"
aidl_gen "$DRM_COMMON_VERSION" \
    -I"$DRM_COMMON_AIDL" \
    -h"$GEN" -o"$GEN" \
    "$DRM_COMMON_AIDL"/android/hardware/drm/*.aidl

echo "build-composer: generating android.hardware.graphics.composer3 v$COMPOSER_VERSION"
aidl_gen "$COMPOSER_VERSION" \
    -I"$COMPOSER_SRC_DIR" -I"$GRAPHICS_COMMON_AIDL" -I"$COMMON_AIDL" \
    -I"$DRM_COMMON_AIDL" -I"$GEN" \
    -h"$GEN" -o"$GEN" \
    "$COMPOSER_SRC_DIR"/android/hardware/graphics/composer3/*.aidl

echo "build-composer: configuring"
cmake -S "$SCRIPT_DIR" -B "$CMAKE_BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-35 \
    -DANDROID_STL=c++_static \
    -DNIKEL_AIDL_GEN="$GEN" \
    -DNIKEL_BINDER_NDK="$BINDER_NDK" \
    -DNIKEL_BINDER_CPP_INCLUDE="$BINDER_CPP_INCLUDE" \
    -DNIKEL_BINDER_PLATFORM_INCLUDE="$BINDER_PLATFORM_INCLUDE" \
    $COMPOSER_V3_FLAG

echo "build-composer: building with $JOBS jobs"
cmake --build "$CMAKE_BUILD" -j "$JOBS"

mkdir -p "$OUT/vendor/bin/hw" "$OUT/vendor/etc/init" "$OUT/vendor/etc/vintf/manifest"
cp "$CMAKE_BUILD/android.hardware.graphics.composer3-service.nikel" \
   "$OUT/vendor/bin/hw/android.hardware.graphics.composer3-service.nikel"
cp "$SCRIPT_DIR/rc/android.hardware.graphics.composer3-service.nikel.rc" \
   "$OUT/vendor/etc/init/android.hardware.graphics.composer3-service.nikel.rc"
cp "$SCRIPT_DIR/vintf/android.hardware.graphics.composer3-service.nikel.xml" \
   "$OUT/vendor/etc/vintf/manifest/android.hardware.graphics.composer3-service.nikel.xml"
if [ "$COMPOSER_VERSION" = 3 ]; then
    sed -i 's|<version>4</version>|<version>3</version>|' \
        "$OUT/vendor/etc/vintf/manifest/android.hardware.graphics.composer3-service.nikel.xml"
fi

STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
if [ -x "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$OUT/vendor/bin/hw/android.hardware.graphics.composer3-service.nikel"
fi

echo
echo "build-composer: done"
ls -l "$OUT/vendor/bin/hw/android.hardware.graphics.composer3-service.nikel"
file "$OUT/vendor/bin/hw/android.hardware.graphics.composer3-service.nikel"
