#!/usr/bin/env bash
#
# Build the 32-bit (armeabi-v7a) nikel gralloc mapper.
#
# Why: the GSI's 32-bit mediaserver32 (MediaPlayer / MediaMetadataRetriever)
# loads mapper.<suffix>.so from the *32-bit* sphal path.  Only the 64-bit
# mapper was shipped, so any 32-bit Codec2 ByteBuffer decode aborted in
# libui with "gralloc-mapper is missing".  This builds the same source as
# mapper.nikel.so for arm32; install it as /vendor/lib/hw/mapper.nikel.so.
#
# Usage:
#   ./build-mapper32.sh
#
# Environment overrides:
#   NDK=/path/to/android-ndk-r27c
#   AOSP=/path/to/AOSP
#
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
# NDK selection: explicit NDK= > ANDROID_NDK_HOME > r30 > r27c fallback
if [ -z "${NDK:-}" ]; then
    if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
    elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
    else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
fi
AOSP=${AOSP:-"$ROOT/AOSP"}
BUILD=${BUILD_DIR:-"$HERE/build-mapper32"}
OUT=$HERE/out
JOBS=${JOBS:-$(nproc)}

[ -f "$NDK/build/cmake/android.toolchain.cmake" ] || {
    echo "NDK not found at $NDK (set NDK=...)" >&2; exit 1; }

# The AIDL generated sources are the V34 (Android 14) set, same as the main
# gralloc build; regenerate them if the tree was checked out without them.
if [ ! -d "$HERE/generated/allocator/gen" ]; then
    GENBASE=$AOSP/prebuilts/vndk/v34/arm64/include/generated-headers
    [ -d "$GENBASE" ] || { echo "missing generated/ and $GENBASE" >&2; exit 1; }
    mkdir -p "$HERE/generated/allocator" "$HERE/generated/common" "$HERE/generated/android-common"
    cp -a "$GENBASE/hardware/interfaces/graphics/allocator/aidl/android.hardware.graphics.allocator-V2-ndk-source/." \
        "$HERE/generated/allocator/"
    cp -a "$GENBASE/hardware/interfaces/graphics/common/aidl/android.hardware.graphics.common-V4-ndk-source/." \
        "$HERE/generated/common/"
    cp -a "$GENBASE/hardware/interfaces/common/aidl/android.hardware.common-V2-ndk-source/." \
        "$HERE/generated/android-common/"
fi

cmake -S "$HERE" -B "$BUILD" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=armeabi-v7a \
    -DANDROID_PLATFORM=android-35 \
    -DANDROID_STL=c++_static \
    -DCMAKE_BUILD_TYPE=Release >/dev/null

cmake --build "$BUILD" --target mapper.nikel -j"$JOBS" >/dev/null

mkdir -p "$OUT"
cp -f "$BUILD/mapper.nikel.so" "$OUT/mapper.nikel.arm32.so"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded \
    "$OUT/mapper.nikel.arm32.so"

echo
echo "Built:"
ls -l "$OUT/mapper.nikel.arm32.so"
sha256sum "$OUT/mapper.nikel.arm32.so"
