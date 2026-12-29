#!/bin/sh
# Build the nikel AIDL V3 vibrator HAL (host-side only).
#
# Output:
#   build-gpu/vibrator/bundle/vendor/bin/hw/android.hardware.vibrator-service.nikel
#   build-gpu/vibrator/bundle/vendor/etc/init/android.hardware.vibrator-service.nikel.rc
#   build-gpu/vibrator/bundle/vendor/etc/vintf/manifest/android.hardware.vibrator-service.nikel.xml
#
# The AIDL used is the AOSP Android 15 "current" vibrator interface, compiled
# as frozen version 3.  This matches the GSI's
# /system/lib64/android.hardware.vibrator-V3-ndk.so client.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
# NDK selection: ANDROID_NDK_HOME > r30 > r27c fallback
if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
BUILD=${NIKEL_VIBRATOR_BUILD:-"$ROOT/build-gpu/vibrator"}
JOBS=${JOBS:-$(nproc)}

AIDL="$AOSP/prebuilts/build-tools/linux-x86/bin/aidl"
VIBRATOR_AIDL="$AOSP/hardware/interfaces/vibrator/aidl"
PERSISTABLE_AIDL="$AOSP/frameworks/native/aidl/binder"
BINDER_PLATFORM_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_platform"
BINDER_CPP_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_cpp"
# The V3 interface uses android.os.PersistableBundle in VendorEffect.  The
# VNDK v34 LLNDK stub does not export APersistableBundle_* (they are NDK35
# additions), so link against the Android 15 full libbinder_ndk extracted
# from the GSI.  The binary's DT_NEEDED stays "libbinder_ndk.so" and the
# device resolves it from /system/lib64 at runtime.
BINDER_NDK=${NIKEL_BINDER_NDK:-"$ROOT/build-gpu/gralloc-prebuilt/libbinder_ndk.so"}
if [ ! -e "$BINDER_NDK" ]; then
    echo "build-vibrator: need an Android 15 full libbinder_ndk.so with" >&2
    echo "build-vibrator: APersistableBundle_*@LIBBINDER_NDK35 (set NIKEL_BINDER_NDK)" >&2
    echo "build-vibrator: expected $ROOT/build-gpu/gralloc-prebuilt/libbinder_ndk.so" >&2
    exit 1
fi

GEN="$BUILD/aidl-gen"
CMAKE_BUILD="$BUILD/cmake"
OUT="$BUILD/bundle"

for path in "$AIDL" "$NDK" "$VIBRATOR_AIDL" "$PERSISTABLE_AIDL" \
            "$BINDER_PLATFORM_INCLUDE" "$BINDER_CPP_INCLUDE" "$BINDER_NDK"; do
    if [ ! -e "$path" ]; then
        echo "build-vibrator: missing $path" >&2
        exit 1
    fi
done

echo "build-vibrator: repository  $ROOT"
echo "build-vibrator: NDK         $NDK"
echo "build-vibrator: AIDL        $AIDL"
echo "build-vibrator: output      $BUILD"

rm -rf "$GEN" "$CMAKE_BUILD" "$OUT"
mkdir -p "$GEN" "$CMAKE_BUILD" "$OUT/vendor/bin/hw" "$OUT/vendor/etc/init" \
         "$OUT/vendor/etc/vintf/manifest"

# AOSP "current" is the V3 interface on the Android 15 branch.  The
# framework client is android.hardware.vibrator-V3-ndk.so on the GSI.
echo "build-vibrator: generating android.hardware.vibrator v3 AIDL"
"$AIDL" --lang=ndk --structured --stability=vintf -v 3 --min_sdk_version=35 \
    -I"$VIBRATOR_AIDL" -I"$PERSISTABLE_AIDL" \
    -h"$GEN" -o"$GEN" \
    "$VIBRATOR_AIDL"/android/hardware/vibrator/*.aidl

grep -q 'static inline const int32_t version = 3;' \
    "$GEN/aidl/android/hardware/vibrator/IVibrator.h"
grep -q 'static inline const int32_t version = 3;' \
    "$GEN/aidl/android/hardware/vibrator/IVibratorManager.h"

echo "build-vibrator: configuring"
cmake -S "$SCRIPT_DIR" -B "$CMAKE_BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-35 \
    -DANDROID_STL=c++_static \
    -DNIKEL_AIDL_GEN="$GEN" \
    -DNIKEL_BINDER_NDK="$BINDER_NDK" \
    -DNIKEL_BINDER_CPP_INCLUDE="$BINDER_CPP_INCLUDE" \
    -DNIKEL_BINDER_PLATFORM_INCLUDE="$BINDER_PLATFORM_INCLUDE"

echo "build-vibrator: building with $JOBS jobs"
cmake --build "$CMAKE_BUILD" -j "$JOBS"

cp "$CMAKE_BUILD/android.hardware.vibrator-service.nikel" \
   "$OUT/vendor/bin/hw/android.hardware.vibrator-service.nikel"
cp "$SCRIPT_DIR/rc/android.hardware.vibrator-service.nikel.rc" \
   "$OUT/vendor/etc/init/android.hardware.vibrator-service.nikel.rc"
cp "$SCRIPT_DIR/vintf/android.hardware.vibrator-service.nikel.xml" \
   "$OUT/vendor/etc/vintf/manifest/android.hardware.vibrator-service.nikel.xml"

STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
if [ -x "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$OUT/vendor/bin/hw/android.hardware.vibrator-service.nikel"
fi

echo
echo "build-vibrator: done"
ls -l "$OUT/vendor/bin/hw/android.hardware.vibrator-service.nikel"
file "$OUT/vendor/bin/hw/android.hardware.vibrator-service.nikel"
