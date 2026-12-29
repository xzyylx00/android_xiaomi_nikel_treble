#!/bin/bash
# Build the AOSP external camera provider for nikel using the platform ABI
# (platform libc++ headers + the GSI's platform libraries), so the reference
# sources compile unchanged.  Host-side only.
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
# NDK selection: ANDROID_NDK_HOME > r30 > r27c fallback
if [ -n "${ANDROID_NDK_HOME:-}" ]; then NDK=$ANDROID_NDK_HOME
elif [ -d "$ROOT/build-gpu/android-ndk-r30" ]; then NDK=$ROOT/build-gpu/android-ndk-r30
else NDK=$ROOT/build-gpu/android-ndk-r27c; fi
CLANG=${NIKEL_PLATFORM_CLANG:-"$AOSP/prebuilts/clang/host/linux-x86/clang-r522817"}
GEN=${NIKEL_AIDL_GEN:-"$ROOT/build-gpu/camera-torch/aidl-gen"}
V=${NIKEL_VNDK_INCLUDE:-"$AOSP/prebuilts/vndk/v34/arm64/include"}
LIBS=${NIKEL_PLATFORM_LIBS:-"/tmp/opencode/camlibs"}
OUT=${NIKEL_CAMERA_EXTERNAL_BUILD:-"$ROOT/build-gpu/camera-external"}
JOBS=${JOBS:-$(nproc)}

SYSROOT="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot"
CXX="$CLANG/bin/clang++"
[ -x "$CXX" ] || { echo "missing platform clang++: $CXX" >&2; exit 1; }
[ -d "$GEN" ] || { echo "missing AIDL gen: $GEN" >&2; exit 1; }
[ -d "$LIBS" ] || { echo "missing platform libs: $LIBS" >&2; exit 1; }

INC="-I $HERE/src -I $GEN"
INC="$INC -I $AOSP/hardware/interfaces/camera/common/default/include"
INC="$INC -I $AOSP/hardware/interfaces/common/support/include"
INC="$INC -I $AOSP/external/libyuv/include"
INC="$INC -I $AOSP/external/tinyxml2"
INC="$INC -I $AOSP/external/libjpeg-turbo -I $AOSP/external/libexif"
for d in \
	AOSP/system/core/libutils/include \
	AOSP/system/core/libcutils/include \
	AOSP/system/logging/liblog/include \
	AOSP/frameworks/native/libs/ui/include \
	AOSP/frameworks/native/libs/math/include \
	AOSP/system/libfmq/include \
	AOSP/system/libfmq/base \
	AOSP/system/libbase/include \
	AOSP/system/core/libsystem/include \
	AOSP/frameworks/native/libs/gralloc/types/include \
	AOSP/system/media/camera/include \
	AOSP/system/media/private/camera/include \
	AOSP/system/core/libsync/include \
	AOSP/system/libhidl/base/include \
	AOSP/system/libhidl/transport/include \
	AOSP/hardware/libhardware/include \
	AOSP/frameworks/native/libs/binder/ndk/include_platform \
	AOSP/frameworks/native/libs/binder/ndk/include_cpp \
	AOSP/frameworks/native/libs/binder/ndk/include_ndk; do
	INC="$INC -I $ROOT/$d"
done
while IFS= read -r d; do
	INC="$INC -I $d"
done < <(find "$V/generated-headers" -type d -name gen 2>/dev/null | grep -v '/bionic/')

CFLAGS="--target=aarch64-linux-android35 --sysroot=$SYSROOT -std=c++17 -O2 -fPIC -fno-rtti -nostdinc++ -isystem $CLANG/include/c++/v1 $INC"
SRCS="$HERE/src/ExternalCameraDevice.cpp
$HERE/src/ExternalCameraDeviceSession.cpp
$HERE/src/ExternalCameraOfflineSession.cpp
$HERE/src/ExternalCameraUtils.cpp
$HERE/src/convert.cpp
$HERE/src/ExternalCameraProvider.cpp
$HERE/src/external-service.cpp
$AOSP/hardware/interfaces/camera/common/default/CameraMetadata.cpp
$AOSP/hardware/interfaces/camera/common/default/VendorTagDescriptor.cpp
$AOSP/hardware/interfaces/camera/common/default/HandleImporter.cpp
$AOSP/hardware/interfaces/camera/common/default/SimpleThread.cpp
$AOSP/hardware/interfaces/camera/common/default/Exif.cpp
$AOSP/hardware/interfaces/common/support/NativeHandle.cpp"

rm -rf "$OUT/obj"
mkdir -p "$OUT/obj"

compile() {
	src=$1
	obj=$OUT/obj/$(echo "$src" | sed 's#^/##; s#/#_#g').o
	$CXX $CFLAGS -DBINDER_STABILITY_SUPPORT -c "$src" -o "$obj"
}
export CXX CFLAGS OUT
export -f compile

echo "build-camera-external: compiling $(echo "$SRCS" | wc -l) reference sources"
echo "$SRCS" | while IFS= read -r s; do
	[ -n "$s" ] || continue
	echo "$s"
done | xargs -P"$JOBS" -I{} bash -c 'compile "$@"' _ {}

echo "build-camera-external: compiling generated AIDL"
find "$GEN" -name '*.cpp' | xargs -P"$JOBS" -I{} bash -c 'compile "$@"' _ {}

OBJS=$(find "$OUT/obj" -name '*.o')
echo "build-camera-external: linking"
$CXX --target=aarch64-linux-android35 --sysroot="$SYSROOT" -fPIE -pie \
	-o "$OUT/android.hardware.camera.provider-V1-nikel-service" \
	$OBJS \
	-L"$LIBS" \
	-Wl,-rpath,/cust/camera/lib64 \
	-Wl,--allow-shlib-undefined \
	-lutils -lui -lfmq -lgralloctypes -lhidlbase -lhidlmemory \
	-lhardware -lbase -lcutils -lsync -lcamera_metadata -ljpeg -lyuv \
	-lexif -ltinyxml2 -lbinder_ndk -llog -lz \
	-l:android.hardware.graphics.mapper@2.0.so \
	-l:android.hardware.graphics.mapper@3.0.so \
	-l:android.hardware.graphics.mapper@4.0.so \
	-l:android.hidl.allocator@1.0.so \
	-l:android.hidl.memory@1.0.so \
	-lc++ -lc -lm -ldl

echo "build-camera-external: done"
ls -l "$OUT/android.hardware.camera.provider-V1-nikel-service"
