#!/bin/sh
# Build the nikel AIDL lights HAL (android.hardware.light.ILights v2).
#
# Host-side only.  Produces:
#   bundle/vendor/bin/hw/android.hardware.light-service.nikel
#   bundle/vendor/etc/init/android.hardware.light-service.nikel.rc
#   bundle/vendor/etc/vintf/manifest/android.hardware.light-service.nikel.xml
#   bundle/test/android.hardware.light-service.nikel-runtime
#   bundle/test/nikel-light-test
#   bundle/test/nikel-light-test-runtime
#
# The production binary is vintf-stable and is only accepted by servicemanager
# after its VINTF fragment has been visible at servicemanager start (i.e. after
# a reboot into the staged image).  The -runtime binary is the same code built
# with system stability so it can be registered by hand on an already-booted
# device for a smoke test.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
# NDK selection: ANDROID_NDK_HOME > r30 > r27c fallback
if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
BUILD=${NIKEL_LIGHTS_BUILD:-"$ROOT/build-gpu/lights"}
JOBS=${JOBS:-$(nproc)}

AIDL="$AOSP/prebuilts/build-tools/linux-x86/bin/aidl"
LIGHT_AIDL="$AOSP/hardware/interfaces/light/aidl"
LIGHT_V2="$LIGHT_AIDL/aidl_api/android.hardware.light/2"
BINDER_PLATFORM_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_platform"
BINDER_CPP_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_cpp"
BINDER_NDK="$AOSP/prebuilts/vndk/v34/arm64/arch-arm64-armv8-a/shared/llndk-stub/libbinder_ndk.so"
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"

GEN_VINTF="$BUILD/aidl-gen-vintf"
GEN_SYSTEM="$BUILD/aidl-gen-system"
RUNTIME_SRC="$BUILD/aidl-src-system"
CMAKE_BUILD="$BUILD/cmake"
OUT="$BUILD/bundle"

for path in "$AIDL" "$NDK" "$LIGHT_V2" "$BINDER_PLATFORM_INCLUDE" \
            "$BINDER_CPP_INCLUDE" "$BINDER_NDK"; do
    if [ ! -e "$path" ]; then
        echo "build-lights: missing $path" >&2
        exit 1
    fi
done

echo "build-lights: repository  $ROOT"
echo "build-lights: NDK         $NDK"
echo "build-lights: AIDL        $AIDL"
echo "build-lights: interface   android.hardware.light v2 (frozen API 2)"
echo "build-lights: output      $BUILD"

rm -rf "$GEN_VINTF" "$GEN_SYSTEM" "$RUNTIME_SRC" "$CMAKE_BUILD" "$OUT"
mkdir -p "$GEN_VINTF" "$GEN_SYSTEM" "$RUNTIME_SRC/android/hardware/light" \
         "$CMAKE_BUILD" "$OUT"

echo "build-lights: generating vintf AIDL"
"$AIDL" --lang=ndk --structured --stability=vintf -v 2 \
    -I"$LIGHT_V2" -h"$GEN_VINTF" -o"$GEN_VINTF" \
    "$LIGHT_V2"/android/hardware/light/*.aidl

# The runtime flavour is only to bypass servicemanager's VINTF declaration
# check on a device that is already booted.  Strip @VintfStability from a copy
# of the frozen v2 AIDL so the generated BnLights does not mark the binder as
# vintf-stable.
echo "build-lights: generating system-stability AIDL for runtime test binary"
for file in "$LIGHT_V2"/android/hardware/light/*.aidl; do
    base=$(basename "$file")
    sed 's/@VintfStability//g' "$file" > "$RUNTIME_SRC/android/hardware/light/$base"
done
# The prebuilt aidl compiler only accepts --stability=vintf for a stability
# level.  Omitting the flag produces a local-stability interface (no
# AIBinder_markVintfStability), which is what the runtime test variant needs.
"$AIDL" --lang=ndk --structured -v 2 \
    -I"$RUNTIME_SRC" -h"$GEN_SYSTEM" -o"$GEN_SYSTEM" \
    "$RUNTIME_SRC"/android/hardware/light/*.aidl

echo "build-lights: configuring"
cmake -S "$SCRIPT_DIR" -B "$CMAKE_BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-35 \
    -DANDROID_STL=c++_static \
    -DNIKEL_AIDL_GEN_VINTF="$GEN_VINTF" \
    -DNIKEL_AIDL_GEN_SYSTEM="$GEN_SYSTEM" \
    -DNIKEL_BINDER_NDK="$BINDER_NDK" \
    -DNIKEL_BINDER_CPP_INCLUDE="$BINDER_CPP_INCLUDE" \
    -DNIKEL_BINDER_PLATFORM_INCLUDE="$BINDER_PLATFORM_INCLUDE"

echo "build-lights: building with $JOBS jobs"
cmake --build "$CMAKE_BUILD" -j "$JOBS"

mkdir -p "$OUT/vendor/bin/hw" "$OUT/vendor/etc/init" \
         "$OUT/vendor/etc/vintf/manifest" "$OUT/test"

cp "$CMAKE_BUILD/android.hardware.light-service.nikel" \
   "$OUT/vendor/bin/hw/android.hardware.light-service.nikel"
cp "$SCRIPT_DIR/rc/android.hardware.light-service.nikel.rc" \
   "$OUT/vendor/etc/init/android.hardware.light-service.nikel.rc"
cp "$SCRIPT_DIR/vintf/android.hardware.light-service.nikel.xml" \
   "$OUT/vendor/etc/vintf/manifest/android.hardware.light-service.nikel.xml"

cp "$CMAKE_BUILD/android.hardware.light-service.nikel-runtime" \
   "$OUT/test/android.hardware.light-service.nikel-runtime"
cp "$CMAKE_BUILD/nikel-light-test" "$OUT/test/nikel-light-test"
cp "$CMAKE_BUILD/nikel-light-test-runtime" "$OUT/test/nikel-light-test-runtime"

cp "$SCRIPT_DIR/deploy-lights-device.sh" "$OUT/test/deploy-lights-device.sh"
cp "$SCRIPT_DIR/test-lights-device.sh" "$OUT/test/test-lights-device.sh"
chmod +x "$OUT/test/"*.sh

if [ -x "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$OUT/vendor/bin/hw/android.hardware.light-service.nikel"
    "$STRIP" --strip-unneeded "$OUT/test/android.hardware.light-service.nikel-runtime"
    "$STRIP" --strip-unneeded "$OUT/test/nikel-light-test"
    "$STRIP" --strip-unneeded "$OUT/test/nikel-light-test-runtime"
fi

echo
echo "build-lights: done"
for file in \
    "$OUT/vendor/bin/hw/android.hardware.light-service.nikel" \
    "$OUT/test/android.hardware.light-service.nikel-runtime" \
    "$OUT/test/nikel-light-test" \
    "$OUT/test/nikel-light-test-runtime"; do
    ls -l "$file"
    file "$file"
done
echo
echo "staged vendor tree: $OUT/vendor"
echo "staged test tree:   $OUT/test"
