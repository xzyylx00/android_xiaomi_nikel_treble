#!/bin/bash
# Assemble the external camera provider into a staging tree for /vendor.
#
# The platform-ABI provider needs the platform libbinder_ndk/libbinder/libc++
# stack.  Those must NOT go into /vendor/lib64: that shadows the GSI's
# libbinder_ndk.so for every other vendor HAL.  They live in the private
# /vendor/lib64/camera-external directory and the service sets
# LD_LIBRARY_PATH to it.
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../../../.." && pwd)
BIN="$ROOT/build-gpu/camera-external/android.hardware.camera.provider-V1-nikel-service"
LIBS=${NIKEL_PLATFORM_LIBS:-/tmp/opencode/camlibs}
OUT=${NIKEL_CAMERA_EXTERNAL_BUNDLE:-"$ROOT/build-gpu/camera-external/bundle"}

[ -f "$BIN" ] || { echo "missing provider binary: $BIN" >&2; exit 1; }
[ -d "$LIBS" ] || { echo "missing platform libs: $LIBS" >&2; exit 1; }

rm -rf "$OUT"
mkdir -p "$OUT/bin/hw" "$OUT/lib64/camera-external" "$OUT/etc/init" \
	"$OUT/etc/vintf/manifest"

install -m 0755 "$BIN" \
	"$OUT/bin/hw/android.hardware.camera.provider-V1-nikel-service"
install -m 0644 "$HERE/rc/android.hardware.camera.provider-V1-nikel-service.rc" \
	"$OUT/etc/init/android.hardware.camera.provider-V1-nikel-service.rc"
install -m 0644 "$HERE/vintf/manifest_nikel_camera.xml" \
	"$OUT/etc/vintf/manifest/manifest_nikel_camera.xml"
install -m 0644 "$HERE/nikel_camera_config.xml" \
	"$OUT/etc/nikel_camera_config.xml"

# Full transitive platform closure of the provider (libc/libm/libdl/ld-android
# stay on the system).  Keep every entry in the private directory.
LIBS_LIST="
android.hardware.common-V2-ndk.so
android.hardware.graphics.allocator-V2-ndk.so
android.hardware.graphics.allocator@2.0.so
android.hardware.graphics.allocator@3.0.so
android.hardware.graphics.allocator@4.0.so
android.hardware.graphics.common-V6-ndk.so
android.hardware.graphics.common@1.0.so
android.hardware.graphics.common@1.1.so
android.hardware.graphics.common@1.2.so
android.hardware.graphics.mapper@2.0.so
android.hardware.graphics.mapper@2.1.so
android.hardware.graphics.mapper@3.0.so
android.hardware.graphics.mapper@4.0.so
android.hidl.allocator@1.0.so
android.hidl.memory.token@1.0.so
android.hidl.memory@1.0.so
libapexsupport.so
libbase.so
libbinder.so
libbinder_ndk.so
libc++.so
libcamera_metadata.so
libcutils.so
libexif.so
libfmq.so
libgralloctypes.so
libhardware.so
libhidlbase.so
libhidlmemory.so
libjpeg.so
liblog.so
libsync.so
libtinyxml2.so
libui.so
libutils.so
libvndksupport.so
libyuv.so
libz.so
"
for l in $LIBS_LIST; do
	[ -f "$LIBS/$l" ] || { echo "missing $LIBS/$l" >&2; exit 1; }
	install -m 0644 "$LIBS/$l" "$OUT/lib64/camera-external/$l"
done

echo "bundle: $OUT"
find "$OUT" -type f | wc -l
du -sh "$OUT"
