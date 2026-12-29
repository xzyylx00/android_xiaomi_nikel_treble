#!/usr/bin/env bash
#
# Build the nikel gralloc allocator (AIDL V2) and mapper (native V5) with the
# NDK r27c CMake toolchain.  No Soong, no full AOSP build.
#
# Usage:
#   ./build-gralloc.sh            # libraries + service
#   NIKEL_BUILD_TESTS=1 ./build-gralloc.sh   # also gbuf-test + gbuf-egl-test
#
# Environment overrides:
#   NDK=/path/to/android-ndk-r27c
#   AOSP=/path/to/AOSP
#   NIKEL_LIBUI_SO=/path/to/libui.so (defaults to <repo>/build-gpu/gralloc-prebuilt/libui.so)

set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
# NDK selection: explicit NDK= > ANDROID_NDK_HOME > r30 > r27c fallback
if [ -z "${NDK:-}" ]; then
    if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
    elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
    else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
fi
AOSP=${AOSP:-$ROOT/AOSP}
BUILD_DIR=${BUILD_DIR:-$HERE/build}
OUT_DIR=$HERE/out

if [ ! -f "$NDK/build/cmake/android.toolchain.cmake" ]; then
    echo "NDK not found at $NDK (set NDK=...)" >&2
    exit 1
fi

# The AIDL generated sources under generated/ are copied from the VNDK v34
# prebuilts (ABI-compatible with libbinder_ndk in NDK r27c).  Re-sync if the
# tree was checked out without them.
if [ ! -d "$HERE/generated/allocator/gen" ]; then
    GENBASE=$AOSP/prebuilts/vndk/v34/arm64/include/generated-headers
    if [ ! -d "$GENBASE" ]; then
        echo "generated/ is missing and AOSP prebuilts not found at $GENBASE" >&2
        exit 1
    fi
    mkdir -p "$HERE/generated/allocator" "$HERE/generated/common" "$HERE/generated/android-common"
    cp -a "$GENBASE/hardware/interfaces/graphics/allocator/aidl/android.hardware.graphics.allocator-V2-ndk-source/." \
        "$HERE/generated/allocator/"
    cp -a "$GENBASE/hardware/interfaces/graphics/common/aidl/android.hardware.graphics.common-V4-ndk-source/." \
        "$HERE/generated/common/"
    cp -a "$GENBASE/hardware/interfaces/common/aidl/android.hardware.common-V2-ndk-source/." \
        "$HERE/generated/android-common/"
fi

# The NDK ships only a stub libbinder_ndk.so (no AServiceManager_*/ABinderProcess_*
# symbols).  Pull the real device library for link time; the binary's DT_NEEDED
# still resolves it from /system/lib64 at runtime.
PREBUILT_DIR=$ROOT/build-gpu/gralloc-prebuilt
mkdir -p "$PREBUILT_DIR"
BINDER_NDK_SO=${NIKEL_BINDER_NDK_SO:-$PREBUILT_DIR/libbinder_ndk.so}
if [ ! -f "$BINDER_NDK_SO" ]; then
    adb pull /system/lib64/libbinder_ndk.so "$BINDER_NDK_SO"
fi

CMAKE_ARGS=(
    -S "$HERE"
    -B "$BUILD_DIR"
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake"
    -DANDROID_ABI=arm64-v8a
    -DANDROID_PLATFORM=android-35
    -DANDROID_STL=c++_static
    -DCMAKE_BUILD_TYPE=Release
    -DNIKEL_BINDER_NDK_SO="$BINDER_NDK_SO"
)

if [ "${NIKEL_BUILD_TESTS:-0}" = "1" ]; then
    LIBUI=${NIKEL_LIBUI_SO:-}
    if [ -z "$LIBUI" ]; then
        mkdir -p "$ROOT/build-gpu/gralloc-prebuilt"
        LIBUI=$ROOT/build-gpu/gralloc-prebuilt/libui.so
        adb pull /system/lib64/libui.so "$LIBUI"
    fi
    MESA_EGL_DIR=${MESA_EGL_DIR:-$ROOT/build-gpu/mesa-android-bundle/lib64/egl}
    DEVICE_LIBCXX_SO=${DEVICE_LIBCXX_SO:-$PREBUILT_DIR/libc++.so}
    if [ ! -f "$DEVICE_LIBCXX_SO" ]; then
        adb pull /system/lib64/libc++.so "$DEVICE_LIBCXX_SO"
    fi
    LIBCXX_CONFIG_DIR=$PREBUILT_DIR/libcxx-config
    mkdir -p "$LIBCXX_CONFIG_DIR"
    # Match the platform libc++ ABI namespace (__1), not the NDK's __ndk1.
    sed 's/_LIBCPP_ABI_NAMESPACE __ndk1/_LIBCPP_ABI_NAMESPACE __1/' \
        "$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include/c++/v1/__config_site" \
        > "$LIBCXX_CONFIG_DIR/__config_site"
    CMAKE_ARGS+=(-DNIKEL_BUILD_TESTS=ON
                 -DNIKEL_LIBUI_SO="$LIBUI"
                 -DAOSP_ROOT="$AOSP"
                 -DMESA_EGL_DIR="$MESA_EGL_DIR"
                 -DLIBCXX_CONFIG_DIR="$LIBCXX_CONFIG_DIR"
                 -DDEVICE_LIBCXX_SO="$DEVICE_LIBCXX_SO")
fi

cmake "${CMAKE_ARGS[@]}"
cmake --build "$BUILD_DIR" -j"$(nproc)"

mkdir -p "$OUT_DIR"
cp -f "$BUILD_DIR/mapper.nikel.so" "$OUT_DIR/"
cp -f "$BUILD_DIR/android.hardware.graphics.allocator-service.nikel" "$OUT_DIR/"
if [ "${NIKEL_BUILD_TESTS:-0}" = "1" ]; then
    cp -f "$BUILD_DIR/gbuf-test" "$OUT_DIR/" 2>/dev/null || true
    cp -f "$BUILD_DIR/gbuf-egl-test" "$OUT_DIR/" 2>/dev/null || true
    cp -f "$BUILD_DIR/yv12-test" "$OUT_DIR/" 2>/dev/null || true
    cp -f "$BUILD_DIR/yv12-alloc-test" "$OUT_DIR/" 2>/dev/null || true
fi

echo
echo "Built:"
ls -l "$OUT_DIR"
file "$OUT_DIR"/* 2>/dev/null | sed 's/^/  /'
