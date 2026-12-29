#!/bin/sh
# Build the nikel AIDL consumer IR HAL (android.hardware.ir.IConsumerIr v1).
#
# Host-side only.  Produces:
#   bundle/vendor/bin/hw/android.hardware.ir-service.nikel
#   bundle/vendor/etc/init/android.hardware.ir-service.nikel.rc
#   bundle/vendor/etc/vintf/manifest/android.hardware.ir-service.nikel.xml
#   bundle/vendor/etc/permissions/android.hardware.consumerir.xml
#   bundle/test/android.hardware.ir-service.nikel-runtime
#   bundle/test/nikel-ir-test
#   bundle/test/nikel-ir-test-runtime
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
BUILD=${NIKEL_IR_BUILD:-"$ROOT/build-gpu/ir"}
JOBS=${JOBS:-$(nproc)}

AIDL="$AOSP/prebuilts/build-tools/linux-x86/bin/aidl"
IR_AIDL="$AOSP/hardware/interfaces/ir/aidl"
IR_V1="$IR_AIDL/aidl_api/android.hardware.ir/1"
BINDER_PLATFORM_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_platform"
BINDER_CPP_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_cpp"
BINDER_NDK="$AOSP/prebuilts/vndk/v34/arm64/arch-arm64-armv8-a/shared/llndk-stub/libbinder_ndk.so"
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"

GEN_VINTF="$BUILD/aidl-gen-vintf"
GEN_SYSTEM="$BUILD/aidl-gen-system"
RUNTIME_SRC="$BUILD/aidl-src-system"
CMAKE_BUILD="$BUILD/cmake"
OUT="$BUILD/bundle"

for path in "$AIDL" "$NDK" "$IR_V1" "$BINDER_PLATFORM_INCLUDE" \
            "$BINDER_CPP_INCLUDE" "$BINDER_NDK"; do
    if [ ! -e "$path" ]; then
        echo "build-ir: missing $path" >&2
        exit 1
    fi
done

echo "build-ir: repository  $ROOT"
echo "build-ir: NDK         $NDK"
echo "build-ir: AIDL        $AIDL"
echo "build-ir: interface   android.hardware.ir v1 (frozen API 1)"
echo "build-ir: output      $BUILD"

rm -rf "$GEN_VINTF" "$GEN_SYSTEM" "$RUNTIME_SRC" "$CMAKE_BUILD" "$OUT"
mkdir -p "$GEN_VINTF" "$GEN_SYSTEM" "$RUNTIME_SRC/android/hardware/ir" \
         "$CMAKE_BUILD" "$OUT"

echo "build-ir: generating vintf AIDL"
"$AIDL" --lang=ndk --structured --stability=vintf -v 1 \
    -I"$IR_V1" -h"$GEN_VINTF" -o"$GEN_VINTF" \
    "$IR_V1"/android/hardware/ir/*.aidl

# The runtime flavour is only to bypass servicemanager's VINTF declaration
# check on a device that is already booted.  Strip @VintfStability from a copy
# of the frozen v1 AIDL so the generated BnConsumerIr does not mark the binder
# as vintf-stable.
echo "build-ir: generating system-stability AIDL for runtime test binary"
for file in "$IR_V1"/android/hardware/ir/*.aidl; do
    base=$(basename "$file")
    sed 's/@VintfStability//g' "$file" > "$RUNTIME_SRC/android/hardware/ir/$base"
done
# The prebuilt aidl compiler only accepts --stability=vintf for a stability
# level.  Omitting the flag produces a local-stability interface (no
# AIBinder_markVintfStability), which is what the runtime test variant needs.
"$AIDL" --lang=ndk --structured -v 1 \
    -I"$RUNTIME_SRC" -h"$GEN_SYSTEM" -o"$GEN_SYSTEM" \
    "$RUNTIME_SRC"/android/hardware/ir/*.aidl

echo "build-ir: configuring"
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

echo "build-ir: building with $JOBS jobs"
cmake --build "$CMAKE_BUILD" -j "$JOBS"

mkdir -p "$OUT/vendor/bin/hw" "$OUT/vendor/etc/init" \
         "$OUT/vendor/etc/vintf/manifest" "$OUT/vendor/etc/permissions" \
         "$OUT/test"

cp "$CMAKE_BUILD/android.hardware.ir-service.nikel" \
   "$OUT/vendor/bin/hw/android.hardware.ir-service.nikel"
cp "$SCRIPT_DIR/rc/android.hardware.ir-service.nikel.rc" \
   "$OUT/vendor/etc/init/android.hardware.ir-service.nikel.rc"
cp "$SCRIPT_DIR/vintf/android.hardware.ir-service.nikel.xml" \
   "$OUT/vendor/etc/vintf/manifest/android.hardware.ir-service.nikel.xml"
cp "$SCRIPT_DIR/permissions/android.hardware.consumerir.xml" \
   "$OUT/vendor/etc/permissions/android.hardware.consumerir.xml"

cp "$CMAKE_BUILD/android.hardware.ir-service.nikel-runtime" \
   "$OUT/test/android.hardware.ir-service.nikel-runtime"
cp "$CMAKE_BUILD/nikel-ir-test" "$OUT/test/nikel-ir-test"
cp "$CMAKE_BUILD/nikel-ir-test-runtime" "$OUT/test/nikel-ir-test-runtime"

cp "$SCRIPT_DIR/deploy-ir-device.sh" "$OUT/test/deploy-ir-device.sh"
cp "$SCRIPT_DIR/test-ir-device.sh" "$OUT/test/test-ir-device.sh"
chmod +x "$OUT/test/"*.sh

if [ -x "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$OUT/vendor/bin/hw/android.hardware.ir-service.nikel"
    "$STRIP" --strip-unneeded "$OUT/test/android.hardware.ir-service.nikel-runtime"
    "$STRIP" --strip-unneeded "$OUT/test/nikel-ir-test"
    "$STRIP" --strip-unneeded "$OUT/test/nikel-ir-test-runtime"
fi

echo
echo "build-ir: done"
for file in \
    "$OUT/vendor/bin/hw/android.hardware.ir-service.nikel" \
    "$OUT/test/android.hardware.ir-service.nikel-runtime" \
    "$OUT/test/nikel-ir-test" \
    "$OUT/test/nikel-ir-test-runtime"; do
    ls -l "$file"
    file "$file"
done
echo
echo "staged vendor tree: $OUT/vendor"
echo "staged test tree:   $OUT/test"
