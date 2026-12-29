#!/bin/sh
# Build the nikel sensors AIDL HAL (host-side only).
#
# Target: android.hardware.sensors.ISensors/default, AIDL version 3.
# The GSI carries android.hardware.sensors-V3-ndk.so whose interface hash is
# 8cdc9f2e...; the AOSP tree here only freezes versions 1 and 2, so the current
# sensors AIDL is generated with -v 3 and that exact hash.  The method set is
# identical to V2; V3 adds SensorType::MOISTURE_INTRUSION.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
# NDK selection: ANDROID_NDK_HOME > r30 > r27c fallback
if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
BUILD=${NIKEL_SENSORS_BUILD:-"$ROOT/build-gpu/sensors"}
JOBS=${JOBS:-$(nproc)}

AIDL="$AOSP/prebuilts/build-tools/linux-x86/bin/aidl"
AIDL_SENSORS="$AOSP/hardware/interfaces/sensors/aidl"
AIDL_COMMON="$AOSP/hardware/interfaces/common/aidl"
AIDL_FMQ="$AOSP/hardware/interfaces/common/fmq/aidl"
COMMON_FROZEN="$AIDL_COMMON/aidl_api/android.hardware.common/2"
FMQ_FROZEN="$AIDL_FMQ/aidl_api/android.hardware.common.fmq/1"

BINDER_NDK="$AOSP/prebuilts/vndk/v34/arm64/arch-arm64-armv8-a/shared/llndk-stub/libbinder_ndk.so"
BINDER_CPP_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_cpp"
BINDER_PLATFORM_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_platform"
FMQ_INCLUDE="$AOSP/system/libfmq/include"
FMQ_BASE="$AOSP/system/libfmq/base"
FMQ_SRC="$AOSP/system/libfmq"
LIBBASE_INCLUDE="$AOSP/system/libbase/include"
LIBCUTILS_INCLUDE="$AOSP/system/core/libcutils/include"
LIBUTILS_INCLUDE="$AOSP/system/core/libutils/include"
LIBLOG_INCLUDE="$AOSP/system/logging/liblog/include"
LIBFMQ="$AOSP/prebuilts/vndk/v34/arm64/arch-arm64-armv8-a/shared/vndk-core/libfmq.so"
LIBCUTILS="$AOSP/prebuilts/vndk/v34/arm64/arch-arm64-armv8-a/shared/vndk-sp/libcutils.so"
LIBUTILS="$AOSP/prebuilts/vndk/v34/arm64/arch-arm64-armv8-a/shared/vndk-sp/libutils.so"

SENSORS_HASH=8cdc9f2ea08fd57e6c60a600fea28a51a2ff12f9
SENSORS_VERSION=3

GEN="$BUILD/aidl-gen"
CMAKE_BUILD="$BUILD/cmake"
OUT="$BUILD/bundle"

for path in "$AIDL" "$NDK" "$AIDL_SENSORS" "$COMMON_FROZEN" "$FMQ_FROZEN" \
            "$BINDER_NDK" "$BINDER_CPP_INCLUDE" "$BINDER_PLATFORM_INCLUDE" \
            "$FMQ_INCLUDE" "$FMQ_BASE" "$LIBBASE_INCLUDE" "$LIBCUTILS_INCLUDE" \
            "$LIBUTILS_INCLUDE" "$LIBLOG_INCLUDE" "$FMQ_SRC/EventFlag.cpp" \
            "$LIBCUTILS" "$LIBUTILS"; do
    if [ ! -e "$path" ]; then
        echo "build-sensors: missing $path" >&2
        exit 1
    fi
done

echo "build-sensors: repository  $ROOT"
echo "build-sensors: NDK         $NDK"
echo "build-sensors: AIDL        $AIDL"
echo "build-sensors: version     $SENSORS_VERSION (hash $SENSORS_HASH)"
echo "build-sensors: output      $BUILD"

rm -rf "$GEN" "$CMAKE_BUILD" "$OUT"
mkdir -p "$GEN" "$CMAKE_BUILD" "$OUT"

aidl_gen() {
    "$AIDL" --lang=ndk --structured --stability=vintf "$@"
}

echo "build-sensors: generating android.hardware.common v2"
aidl_gen -v 2 -I"$COMMON_FROZEN" \
    -h"$GEN" -o"$GEN" \
    "$COMMON_FROZEN"/android/hardware/common/*.aidl

echo "build-sensors: generating android.hardware.common.fmq v1"
aidl_gen -v 1 -I"$FMQ_FROZEN" -I"$COMMON_FROZEN" \
    -h"$GEN" -o"$GEN" \
    "$FMQ_FROZEN"/android/hardware/common/fmq/*.aidl

echo "build-sensors: generating android.hardware.sensors v$SENSORS_VERSION"
aidl_gen -v "$SENSORS_VERSION" --hash="$SENSORS_HASH" \
    -I"$AIDL_SENSORS" -I"$AIDL_COMMON" -I"$AIDL_FMQ" \
    -h"$GEN" -o"$GEN" \
    "$AIDL_SENSORS"/android/hardware/sensors/*.aidl

if ! grep -q "static inline const int32_t version = $SENSORS_VERSION;" \
        "$GEN/aidl/android/hardware/sensors/ISensors.h"; then
    echo "build-sensors: generated ISensors version is not $SENSORS_VERSION" >&2
    exit 1
fi
if ! grep -q "$SENSORS_HASH" "$GEN/aidl/android/hardware/sensors/ISensors.h"; then
    echo "build-sensors: generated ISensors hash is not $SENSORS_HASH" >&2
    exit 1
fi

echo "build-sensors: configuring"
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
    -DNIKEL_FMQ_INCLUDE="$FMQ_INCLUDE" \
    -DNIKEL_FMQ_BASE="$FMQ_BASE" \
    -DNIKEL_FMQ_SRC="$FMQ_SRC" \
    -DNIKEL_LIBBASE_INCLUDE="$LIBBASE_INCLUDE" \
    -DNIKEL_LIBCUTILS_INCLUDE="$LIBCUTILS_INCLUDE" \
    -DNIKEL_LIBUTILS_INCLUDE="$LIBUTILS_INCLUDE" \
    -DNIKEL_LIBLOG_INCLUDE="$LIBLOG_INCLUDE" \
    -DNIKEL_LIBCUTILS="$LIBCUTILS" \
    -DNIKEL_LIBUTILS="$LIBUTILS"

echo "build-sensors: building with $JOBS jobs"
cmake --build "$CMAKE_BUILD" -j "$JOBS"

mkdir -p "$OUT/vendor/bin/hw" "$OUT/vendor/etc/init" \
         "$OUT/vendor/etc/vintf/manifest" "$OUT/test"
cp "$CMAKE_BUILD/android.hardware.sensors-service.nikel" \
   "$OUT/vendor/bin/hw/android.hardware.sensors-service.nikel"
cp "$SCRIPT_DIR/rc/android.hardware.sensors-service.nikel.rc" \
   "$OUT/vendor/etc/init/android.hardware.sensors-service.nikel.rc"
cp "$SCRIPT_DIR/vintf/android.hardware.sensors-service.nikel.xml" \
   "$OUT/vendor/etc/vintf/manifest/android.hardware.sensors-service.nikel.xml"
if [ -x "$CMAKE_BUILD/sensors_hal_smoke" ]; then
    cp "$CMAKE_BUILD/sensors_hal_smoke" "$OUT/test/sensors_hal_smoke"
fi
if [ -x "$CMAKE_BUILD/sensors_hal_smoke-runtime" ]; then
    cp "$CMAKE_BUILD/sensors_hal_smoke-runtime" "$OUT/test/sensors_hal_smoke-runtime"
fi
cp "$CMAKE_BUILD/android.hardware.sensors-service.nikel-runtime" \
   "$OUT/test/android.hardware.sensors-service.nikel-runtime"

STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
READELF="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"
if [ -x "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$OUT/vendor/bin/hw/android.hardware.sensors-service.nikel"
    [ -f "$OUT/test/sensors_hal_smoke" ] && \
        "$STRIP" --strip-unneeded "$OUT/test/sensors_hal_smoke"
    [ -f "$OUT/test/sensors_hal_smoke-runtime" ] && \
        "$STRIP" --strip-unneeded "$OUT/test/sensors_hal_smoke-runtime"
    [ -f "$OUT/test/android.hardware.sensors-service.nikel-runtime" ] && \
        "$STRIP" --strip-unneeded "$OUT/test/android.hardware.sensors-service.nikel-runtime"
fi

{
    echo "build: $(date -u '+%Y-%m-%dT%H:%M:%SZ')"
    echo "ndk: $NDK"
    echo "aidl: $AIDL"
    echo "sensors version: $SENSORS_VERSION"
    echo "sensors hash: $SENSORS_HASH"
    echo
    echo "== artifacts =="
    for f in \
        "$OUT/vendor/bin/hw/android.hardware.sensors-service.nikel" \
        "$OUT/vendor/etc/init/android.hardware.sensors-service.nikel.rc" \
        "$OUT/vendor/etc/vintf/manifest/android.hardware.sensors-service.nikel.xml" \
        "$OUT/test/android.hardware.sensors-service.nikel-runtime" \
        "$OUT/test/sensors_hal_smoke" \
        "$OUT/test/sensors_hal_smoke-runtime"; do
        [ -f "$f" ] || continue
        size=$(stat -c %s "$f")
        sha=$(sha256sum "$f" | cut -d' ' -f1)
        echo "$sha  $size  ${f#"$OUT/"}"
    done
    echo
    echo "== dynamic dependencies =="
    "$READELF" -d "$OUT/vendor/bin/hw/android.hardware.sensors-service.nikel" |
        grep NEEDED || true
} > "$OUT/artifacts.txt" 2>&1

echo
echo "build-sensors: done"
cat "$OUT/artifacts.txt"
