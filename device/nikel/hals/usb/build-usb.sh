#!/bin/sh
# Build the nikel USB HAL bundle.
#
# One process implements both services the Android 15 GSI needs:
#   android.hardware.usb.IUsb/default          (port/role manager, no ports)
#   android.hardware.usb.gadget.IUsbGadget/default (configfs + FunctionFS)
#
# Output (host-side only):
#   build-gpu/usb/bundle/vendor/bin/hw/android.hardware.usb-service.nikel
#   build-gpu/usb/bundle/vendor/etc/init/android.hardware.usb-service.nikel.rc
#   build-gpu/usb/bundle/vendor/etc/vintf/manifest/android.hardware.usb-service.nikel.xml
#   build-gpu/usb/bundle/test/android.hardware.usb-service.nikel-runtime
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
# NDK selection: ANDROID_NDK_HOME > r30 > r27c fallback
if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
BUILD=${NIKEL_USB_BUILD:-"$ROOT/build-gpu/usb"}
JOBS=${JOBS:-$(nproc)}

AIDL="$AOSP/prebuilts/build-tools/linux-x86/bin/aidl"
USB_FROZEN="$AOSP/hardware/interfaces/usb/aidl/aidl_api/android.hardware.usb/3"
GADGET_FROZEN="$AOSP/hardware/interfaces/usb/gadget/aidl/aidl_api/android.hardware.usb.gadget/1"
BINDER_CPP_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_cpp"
BINDER_PLATFORM_INCLUDE="$AOSP/frameworks/native/libs/binder/ndk/include_platform"
BINDER_NDK=${NIKEL_BINDER_NDK:-"$ROOT/build-gpu/gralloc-prebuilt/libbinder_ndk.so"}
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"

for path in "$AIDL" "$NDK" "$USB_FROZEN" "$GADGET_FROZEN" \
            "$BINDER_CPP_INCLUDE" "$BINDER_PLATFORM_INCLUDE" "$BINDER_NDK"; do
    [ -e "$path" ] || { echo "build-usb: missing $path" >&2; exit 1; }
done

GEN_VINTF="$BUILD/aidl-gen-vintf"
GEN_SYSTEM="$BUILD/aidl-gen-system"
RUNTIME_SRC="$BUILD/aidl-src-system"
CMAKE_BUILD="$BUILD/cmake"
OUT="$BUILD/bundle"

echo "build-usb: repository $ROOT"
echo "build-usb: NDK        $NDK"
echo "build-usb: AIDL       $AIDL"
echo "build-usb: output     $BUILD"

rm -rf "$GEN_VINTF" "$GEN_SYSTEM" "$RUNTIME_SRC" "$CMAKE_BUILD" "$OUT"
mkdir -p "$GEN_VINTF" "$GEN_SYSTEM" "$CMAKE_BUILD" "$OUT" \
         "$RUNTIME_SRC/android/hardware/usb" \
         "$RUNTIME_SRC/android/hardware/usb/gadget"

echo "build-usb: generating VINTF AIDL"
"$AIDL" --lang=ndk --structured --stability=vintf -v 3 \
    -I"$USB_FROZEN" -h"$GEN_VINTF" -o"$GEN_VINTF" \
    "$USB_FROZEN"/android/hardware/usb/*.aidl
"$AIDL" --lang=ndk --structured --stability=vintf -v 1 \
    -I"$GADGET_FROZEN" -h"$GEN_VINTF" -o"$GEN_VINTF" \
    "$GADGET_FROZEN"/android/hardware/usb/gadget/*.aidl

echo "build-usb: generating local-stability AIDL for runtime smoke test"
for file in "$USB_FROZEN"/android/hardware/usb/*.aidl; do
    sed 's/@VintfStability//g' "$file" > "$RUNTIME_SRC/android/hardware/usb/$(basename "$file")"
done
for file in "$GADGET_FROZEN"/android/hardware/usb/gadget/*.aidl; do
    sed 's/@VintfStability//g' "$file" > "$RUNTIME_SRC/android/hardware/usb/gadget/$(basename "$file")"
done
"$AIDL" --lang=ndk --structured -v 3 \
    -I"$RUNTIME_SRC" -h"$GEN_SYSTEM" -o"$GEN_SYSTEM" \
    "$RUNTIME_SRC"/android/hardware/usb/*.aidl
"$AIDL" --lang=ndk --structured -v 1 \
    -I"$RUNTIME_SRC" -h"$GEN_SYSTEM" -o"$GEN_SYSTEM" \
    "$RUNTIME_SRC"/android/hardware/usb/gadget/*.aidl

echo "build-usb: configuring"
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

echo "build-usb: building with $JOBS jobs"
cmake --build "$CMAKE_BUILD" -j "$JOBS"

mkdir -p "$OUT/vendor/bin/hw" "$OUT/vendor/etc/init" \
         "$OUT/vendor/etc/vintf/manifest" "$OUT/test"
cp "$CMAKE_BUILD/android.hardware.usb-service.nikel" \
   "$OUT/vendor/bin/hw/android.hardware.usb-service.nikel"
cp "$SCRIPT_DIR/rc/android.hardware.usb-service.nikel.rc" \
   "$OUT/vendor/etc/init/android.hardware.usb-service.nikel.rc"
cp "$SCRIPT_DIR/vintf/android.hardware.usb-service.nikel.xml" \
   "$OUT/vendor/etc/vintf/manifest/android.hardware.usb-service.nikel.xml"
cp "$CMAKE_BUILD/android.hardware.usb-service.nikel-runtime" \
   "$OUT/test/android.hardware.usb-service.nikel-runtime"

if [ -x "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$OUT/vendor/bin/hw/android.hardware.usb-service.nikel"
    "$STRIP" --strip-unneeded "$OUT/test/android.hardware.usb-service.nikel-runtime"
fi

{
    echo "build: $(date -u '+%Y-%m-%dT%H:%M:%SZ')"
    for f in "$OUT/vendor/bin/hw/android.hardware.usb-service.nikel" \
             "$OUT/vendor/etc/init/android.hardware.usb-service.nikel.rc" \
             "$OUT/vendor/etc/vintf/manifest/android.hardware.usb-service.nikel.xml" \
             "$OUT/test/android.hardware.usb-service.nikel-runtime"; do
        echo "$(sha256sum "$f" | cut -d' ' -f1)  $(stat -c %s "$f")  ${f#"$OUT/"}"
    done
} > "$OUT/artifacts.txt"

echo
cat "$OUT/artifacts.txt"
