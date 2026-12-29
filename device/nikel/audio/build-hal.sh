#!/bin/bash
# Build the nikel MT6797 goldfish/ranchu HIDL audio HAL standalone.
#
# REQUIRES these AOSP subtrees (restored from AOSP/aosp.tar.gz if missing):
#   bionic/, external/libcxx/, external/tinyalsa_new/,
#   frameworks/av/media/libaudioutils/, system/media/audio_utils/,
#   hardware/interfaces/audio/, device/generic/goldfish/
#
# Reuses the AOSP tree's goldfish audio sources (already patched: null-safe
# mixer, MT6351 controls, PCM 0 out / PCM 3 in, speaker+headphone routing)
# and the prebuilt AOSP clang/hidl-gen.  The only generated pieces are the
# HIDL headers and a small XSDC enum stub (hal/gen_xsdc_enums.py).
#
# Host-only.  The only device access is `adb pull` of the platform libs used
# at link time; no writes/flash.
#
# Usage:
#   ./build-hal.sh                 # pull link libs from the device
#   LIBS_DIR=/path/to/libs ./build-hal.sh   # reuse already-pulled libs
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
AOSP="$ROOT/AOSP"
# Keep scratch inside the workspace; /tmp is a small tmpfs and off-limits.
WORK="${WORK:-$ROOT/.tmp-hal-new/audio-work}"
OUT="$HERE/out"
# Toolchain selection: explicit NIKEL_PLATFORM_CLANG > NDK r30 (preferred,
# honouring ANDROID_NDK_HOME) > r27c > AOSP clang-r522817 fallback.
# r530567 was removed when AOSP was pruned; r522817 is the camera HAL toolchain.
if [ -n "${NIKEL_PLATFORM_CLANG:-}" ]; then
    CLANG_BASE="$NIKEL_PLATFORM_CLANG"
elif [ -n "${ANDROID_NDK_HOME:-}" ] && [ -x "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++" ]; then
    CLANG_BASE="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64"
elif [ -x "$ROOT/build-gpu/android-ndk-r30/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++" ]; then
    CLANG_BASE="$ROOT/build-gpu/android-ndk-r30/toolchains/llvm/prebuilt/linux-x86_64"
elif [ -x "$ROOT/build-gpu/android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++" ]; then
    CLANG_BASE="$ROOT/build-gpu/android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64"
elif [ -x "$AOSP/prebuilts/clang/host/linux-x86/clang-r530567/bin/clang++" ]; then
    CLANG_BASE="$AOSP/prebuilts/clang/host/linux-x86/clang-r530567"
else
    CLANG_BASE="$AOSP/prebuilts/clang/host/linux-x86/clang-r522817"
fi
CLANG="$CLANG_BASE/bin/clang++"
HIDL="$AOSP/prebuilts/build-tools/linux-x86/bin/hidl-gen"
XSD="$AOSP/hardware/interfaces/audio/7.1/config/audio_policy_configuration.xsd"
# Platform link libs: build/audio/libs holds the device closure pulled on
# 2026-12-23; handoff/ was archived (backup/handoff-archive-2026-12-23.tar.gz).
P26="$ROOT/build/audio/libs"

for f in "$CLANG" "$HIDL" "$XSD" "$HERE/gen_xsdc_enums.py"; do
    [ -e "$f" ] || { echo "missing $f" >&2; exit 1; }
done

rm -rf "$WORK"
mkdir -p "$WORK"/{hidl,xsdc,sysroot/include,obj,libs} "$OUT"

echo "== 1. HIDL headers =="
"$HIDL" -o "$WORK/hidl" -L c++-headers -p "$AOSP" \
    -r android.hardware:"$AOSP/hardware/interfaces" \
    -r android.hidl:"$AOSP/system/libhidl/transport" \
    android.hidl.base@1.0 android.hidl.safe_union@1.0 android.hidl.manager@1.0 \
    android.hardware.audio.common@7.0 android.hardware.audio.effect@7.0 \
    android.hardware.audio@7.0 android.hardware.audio@7.1

echo "== 2. XSDC enum stub =="
python3 "$HERE/gen_xsdc_enums.py" "$XSD" \
    "$WORK/xsdc/android_audio_policy_configuration_V7_1_enums.h" \
    "$WORK/xsdc/xsd_enums.cpp"

echo "== 3. bionic sysroot shim =="
ln -sfn "$AOSP/bionic/libc/kernel/uapi/asm-arm64/asm" \
    "$WORK/sysroot/include/asm"

echo "== 4. link libraries =="
LIBS="${LIBS_DIR:-}"
if [ -n "$LIBS" ]; then
    echo "using LIBS_DIR=$LIBS"
    cp -a "$LIBS"/. "$WORK/libs/"
else
    for l in libhidlbase.so libutils.so libcutils.so liblog.so libbase.so \
             libfmq.so libprocessgroup.so libc++.so; do
        adb pull "/system/lib64/$l" "$WORK/libs/$l" >/dev/null
    done
    for l in libc.so libm.so libdl.so; do
        adb pull "/apex/com.android.runtime/lib64/bionic/$l" \
            "$WORK/libs/$l" >/dev/null
    done
    cp -a "$P26"/*.so "$WORK/libs/"
fi

RES=$("$CLANG" -print-resource-dir)
INC="-nostdinc
 -isystem $AOSP/external/libcxx/include
 -isystem $AOSP/bionic/libc/include
 -isystem $AOSP/bionic/libm/include
 -isystem $AOSP/bionic/libdl/include
 -isystem $AOSP/bionic/libc/kernel/uapi
 -isystem $AOSP/bionic/libc/kernel/android/uapi
 -isystem $WORK/sysroot/include
 -isystem $RES/include
 -I$WORK/hidl
 -I$WORK/xsdc
 -I$AOSP/hardware/interfaces/audio/common/7.1/enums/include
 -I$AOSP/system/libhidl/base/include
 -I$AOSP/system/libhidl/transport/include
 -I$AOSP/system/core/libutils/include
 -I$AOSP/system/core/libcutils/include
 -I$AOSP/system/logging/liblog/include
 -I$AOSP/system/libbase/include
 -I$AOSP/system/libfmq/include
 -I$AOSP/system/libfmq/base
 -I$AOSP/system/core/libprocessgroup/include
 -I$AOSP/system/core/libsystem/include
 -I$AOSP/system/media/audio/include
 -I$AOSP/system/media/audio_utils/include
 -I$AOSP/frameworks/av/media/libaudioutils/include
 -I$AOSP/external/tinyalsa_new/include
 -I$AOSP/hardware/interfaces/audio/common/all-versions/util/include
 -I$AOSP/device/generic/goldfish/libdebug/include"

SRCS="entry device_factory primary_device stream_common stream_in stream_out
      io_thread device_port_source device_port_sink talsa ring_buffer
      audio_ops util"

echo "== 5. compile =="
for f in $SRCS; do
    "$CLANG" --target=aarch64-linux-android35 -std=c++17 -O2 -fPIC \
        -fno-rtti -fno-exceptions -ffunction-sections -fdata-sections \
        -DLOG_TAG=\"android.hardware.audio@7.1-impl.ranchu\" \
        -DMAJOR_VERSION=7 -DMINOR_VERSION=1 \
        -DCOMMON_TYPES_MINOR_VERSION=0 -DCORE_TYPES_MINOR_VERSION=0 \
        -include common/all-versions/VersionMacro.h $INC \
        -c "$AOSP/device/generic/goldfish/audio/$f.cpp" \
        -o "$WORK/obj/$f.o"
done
"$CLANG" --target=aarch64-linux-android35 -std=c++17 -O2 -fPIC \
    -fno-rtti -fno-exceptions -ffunction-sections -fdata-sections \
    -fvisibility=hidden $INC \
    -c "$WORK/xsdc/xsd_enums.cpp" -o "$WORK/obj/xsd_enums.o"

echo "== 6. link + strip =="
"$CLANG" --target=aarch64-linux-android35 -shared -fPIC -nostdlib \
    -Wl,-soname,android.hardware.audio@7.1-impl.ranchu.so \
    -Wl,--allow-shlib-undefined \
    -Wl,-u,HIDL_FETCH_IDevicesFactory \
    -L"$WORK/libs" "$WORK"/obj/*.o \
    "$RES/lib/linux/libclang_rt.builtins-aarch64-android.a" \
    -l:android.hardware.audio@7.1.so \
    -l:android.hardware.audio@7.0.so \
    -l:android.hardware.audio@7.0-util.so \
    -l:android.hardware.audio.common@7.0.so \
    -l:android.hardware.audio.common@7.0-util.so \
    -l:libaudioutils.so -l:libbase.so -l:libcutils.so -l:libhidlbase.so \
    -l:liblog.so -l:libtinyalsav2.so -l:libutils.so -l:libfmq.so \
    -l:libprocessgroup.so -l:libc++.so -l:libc.so -l:libm.so -l:libdl.so \
    -o "$OUT/android.hardware.audio@7.1-impl.ranchu.so"

"$CLANG_BASE/bin/llvm-strip" \
    --strip-all "$OUT/android.hardware.audio@7.1-impl.ranchu.so"

echo "== done =="
file "$OUT/android.hardware.audio@7.1-impl.ranchu.so"
sha256sum "$OUT/android.hardware.audio@7.1-impl.ranchu.so"
