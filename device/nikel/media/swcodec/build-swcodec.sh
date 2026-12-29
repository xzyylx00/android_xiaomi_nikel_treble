#!/usr/bin/env bash
#
# Build media.swcodec Codec2 software video decoders that output RGBA_8888.
#
# Android 15 GSI software video decoders allocate their output blocks as
# HAL_PIXEL_FORMAT_YV12.  The nikel gralloc mapper cannot import YV12 into the
# GLES RenderEngine that SurfaceFlinger uses, so playback is impossible.  The
# patched components:
#
#   * expose C2StreamPixelFormatInfo::output = HAL_PIXEL_FORMAT_RGBA_8888,
#   * fetch RGBA_8888 output blocks from the C2 block pool (surface and
#     graphic allocators), and
#   * decode into a private I420 staging buffer, converting each frame with
#     libyuv (matrix/range taken from the stream's color aspects) before it is
#     handed to the consumer.
#
# The result is a drop-in replacement for the same SONAME under
# /apex/com.android.media.swcodec/lib64/.  Libraries are built with the
# platform clang and platform libc++ (ABI namespace __1), linked against the
# exact libraries from the device APEX, with cross-DSO CFI enabled (the GSI
# builds the swcodec APEX that way).
#
# Usage:
#   ./build-swcodec.sh                       # AVC + HEVC
#   DECODERS=avc ./build-swcodec.sh          # only AVC
#   NIKEL_SWCODEC_STRIP=0 ./build-swcodec.sh # keep symbols
#
# Environment overrides:
#   AOSP=/path/to/AOSP                (default <repo>/AOSP)
#   NDK=/path/to/android-ndk-r27c     (default <repo>/build-gpu/android-ndk-r27c)
#   NIKEL_PLATFORM_CLANG=...          (default <AOSP>/prebuilts/clang/host/linux-x86/clang-r522817)
#
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
# NDK selection: explicit NDK= > ANDROID_NDK_HOME > r30 > r27c fallback
if [ -z "${NDK:-}" ]; then
    if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
    elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
    else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
fi
CLANG=${NIKEL_PLATFORM_CLANG:-"$AOSP/prebuilts/clang/host/linux-x86/clang-r522817"}
BUILD=${NIKEL_SWCODEC_BUILD:-"$HERE/build"}
OUT=${NIKEL_SWCODEC_OUT:-"$HERE/out"}
LIBS=${NIKEL_SWCODEC_LIBS:-"$BUILD/platform-libs"}
JOBS=${JOBS:-$(nproc)}
DECODERS=${DECODERS:-"avc hevc"}
COMPONENTS=$AOSP/frameworks/av/media/codec2/components
CFI_BLOCKLIST=$AOSP/external/compiler-rt/lib/cfi/cfi_blocklist.txt
EXPORTS=$COMPONENTS/base/exports.lds
CFI_EXPORTS=$AOSP/build/soong/cc/config/cfi_exports.map

for p in "$CLANG/bin/clang++" "$NDK/build/cmake/android.toolchain.cmake" \
         "$CFI_BLOCKLIST" "$EXPORTS" "$CFI_EXPORTS"; do
    [ -e "$p" ] || { echo "missing required path: $p" >&2; exit 1; }
done

SYSROOT=$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot
CXX=$CLANG/bin/clang++
STRIP=$CLANG/bin/llvm-strip

# ---------------------------------------------------------------------------
# Platform libraries, taken from the running device APEX so SONAMEs and
# symbol-version requirements match exactly.  Link-time only.
# ---------------------------------------------------------------------------
mkdir -p "$LIBS"
pull_lib() {
    local name=$1 dir
    for dir in /apex/com.android.media.swcodec/lib64 /system/lib64; do
        if adb shell "test -f $dir/$name" >/dev/null 2>&1; then
            adb pull "$dir/$name" "$LIBS/$name" >/dev/null 2>&1
            return 0
        fi
    done
    echo "cannot find $name on device" >&2
    return 1
}
required_libs=(
    libcodec2_soft_common.so libcodec2_vndk.so libcodec2.so
    libcodec2_hal_common.so libsfplugin_ccodec_utils.so
    libstagefright_foundation.so libutils.so libcutils.so libbase.so
    libc++.so liblog.so
)
missing=0
for l in "${required_libs[@]}"; do [ -f "$LIBS/$l" ] || missing=1; done
if [ "$missing" = 1 ]; then
    echo "build-swcodec: pulling platform libraries from device"
    for l in "${required_libs[@]}"; do
        [ -f "$LIBS/$l" ] || pull_lib "$l"
    done
fi

COMMON_INC=(
    -I "$COMPONENTS/base/include"
    -I "$AOSP/frameworks/av/media/codec2/core/include"
    -I "$AOSP/frameworks/av/media/codec2/vndk/include"
    -I "$AOSP/frameworks/av/media/codec2/sfplugin/utils"
    -I "$AOSP/frameworks/av/media/module/foundation/include"
    -I "$AOSP/frameworks/av/media/libstagefright/foundation/include"
    -I "$AOSP/frameworks/native/libs/ui/include"
    -I "$AOSP/frameworks/native/libs/nativewindow/include"
    -I "$AOSP/frameworks/native/libs/arect/include"
    -I "$AOSP/frameworks/native/libs/gralloc/types/include"
    -I "$AOSP/frameworks/native/headers/media_plugin"
    -I "$AOSP/system/core/libutils/include"
    -I "$AOSP/system/core/libcutils/include"
    -I "$AOSP/system/logging/liblog/include"
    -I "$AOSP/system/libbase/include"
    -I "$AOSP/system/core/libsystem/include"
    -I "$AOSP/system/core/libsync/include"
    -I "$AOSP/hardware/libhardware/include"
    -I "$AOSP/external/libyuv/include"
)
CFLAGS=(
    --target=aarch64-linux-android35 --sysroot="$SYSROOT"
    -std=c++17 -O2 -fPIC -fno-rtti -fno-exceptions
    -nostdinc++ -isystem "$CLANG/include/c++/v1"
    -flto -fsanitize=cfi -fsanitize-cfi-cross-dso
    -fsanitize-ignorelist="$CFI_BLOCKLIST" -fvisibility=default
    -Wall -Werror
)
LDFLAGS=(
    --target=aarch64-linux-android35 --sysroot="$SYSROOT"
    -shared -fPIC -flto -fsanitize=cfi -fsanitize-cfi-cross-dso
    -Wl,-plugin-opt,O1 -Wl,--no-undefined
    -Wl,--version-script="$EXPORTS"
    -Wl,--version-script="$CFI_EXPORTS"
    -Wl,-Bsymbolic
)
LINK_LIBS=(
    -L"$LIBS"
    -l:libcodec2_soft_common.so -l:libcodec2_vndk.so -l:libcodec2.so
    -l:libcodec2_hal_common.so -l:libsfplugin_ccodec_utils.so
    -l:libstagefright_foundation.so -lutils -lcutils -llog -lbase
    -lc++ -lc -lm -ldl
)

# build_static <source-tree> <build-dir> <target>
build_static() {
    local srcdir=$1 builddir=$2 target=$3
    if [ ! -f "$builddir/$target.a" ]; then
        cmake -S "$srcdir" -B "$builddir" -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
            -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-35 \
            -DANDROID_STL=c++_static \
            -DSYSTEM_NAME=Android -DSYSTEM_PROCESSOR=aarch64 \
            -DCMAKE_BUILD_TYPE=Release >/dev/null
    fi
    cmake --build "$builddir" --target "$target" -j"$JOBS" >/dev/null
}

# build_component <name> <component-dir> <source> <patch> <static-lib> <extra-includes...>
build_component() {
    local name=$1 dir=$2 src=$3 patchfile=$4 staticlib=$5
    shift 5
    local work="$BUILD/$name"
    rm -rf "$work"
    mkdir -p "$work"
    cp "$dir/$src" "$dir/${src%.cpp}.h" "$work/"
    ( cd "$work" && patch -p1 --quiet < "$patchfile" )

    echo "build-swcodec: compiling $src (CFI)"
    "$CXX" "${CFLAGS[@]}" "${COMMON_INC[@]}" "$@" \
        -c "$work/$src" -o "$work/$src.o"

    local soname="libcodec2_soft_${name}dec.so"
    echo "build-swcodec: linking $soname"
    mkdir -p "$OUT"
    "$CXX" "${LDFLAGS[@]}" -Wl,-soname,"$soname" -o "$OUT/$soname" \
        "$work/$src.o" "$staticlib" "${LINK_LIBS[@]}"
    if [ "${NIKEL_SWCODEC_STRIP:-1}" = 1 ]; then
        "$STRIP" --strip-unneeded "$OUT/$soname"
    fi
}

for d in $DECODERS; do
    case "$d" in
        avc)
            build_static "$AOSP/external/libavc" "$BUILD/libavc" libavcdec
            build_component avc "$COMPONENTS/avc" C2SoftAvcDec.cpp \
                "$HERE/patches/0001-avcdec-rgba-output.patch" \
                "$BUILD/libavc/libavcdec.a" \
                -I "$AOSP/external/libavc/decoder" -I "$AOSP/external/libavc/common"
            ;;
        hevc)
            build_static "$AOSP/external/libhevc" "$BUILD/libhevc" libhevcdec
            build_component hevc "$COMPONENTS/hevc" C2SoftHevcDec.cpp \
                "$HERE/patches/0001-hevcdec-rgba-output.patch" \
                "$BUILD/libhevc/libhevcdec.a" \
                -I "$AOSP/external/libhevc/decoder" -I "$AOSP/external/libhevc/common"
            ;;
        *)
            echo "unknown decoder: $d (supported: avc hevc)" >&2
            exit 2
            ;;
    esac
done

echo
echo "build-swcodec: done"
ls -l "$OUT"/*.so
sha256sum "$OUT"/*.so
