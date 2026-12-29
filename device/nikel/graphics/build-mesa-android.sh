#!/bin/sh
# Build Mesa's Panfrost Android vendor EGL/GLES stack for nikel.
#
# Output: build-gpu/mesa-android-bundle/
#   lib64/egl/libEGL_mt6797.so, libGLESv1_CM_mt6797.so, libGLESv2_mt6797.so,
#   lib64/egl/libgallium-25.3.6.so, libdrm.so, libexpat.so, libz.so.1.4,
#   lib64/egl/libc++_shared.so  (8 regular files)
#   plus 11 symlinks: libEGL.so -> libEGL.so.1 -> libEGL_mt6797.so,
#   libGLESv1_CM.so/.so.1, libGLESv2.so/.so.2, libgallium_dri.so,
#   libdrm.so.2, libexpat.so.1, libz.so, libz.so.1
#   bin/egl-display-test
#
# This is a host-side cross build.  It reuses the Mesa source tree and the
# zlib/libdrm/expat prefix produced by build-mesa.sh, and the native CLC /
# precompiler host tools it builds (Mesa >= 25.1 panfrost embeds OpenCL
# shaders and cannot be built without mesa_clc/vtn_bindgen2/panfrost_compile).
#
# Versions: MESA_VER / LIBDRM_VER / ZLIB_VER / EXPAT_VER / SDK.  NDK r30 is
# the default; set ANDROID_NDK_HOME to override.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
BUILD=${BUILD:-"$ROOT/build-gpu"}
NDK=${ANDROID_NDK_HOME:-"$BUILD/android-ndk-r30"}
MESA_VER=${MESA_VER:-25.3.6}
LIBDRM_VER=${LIBDRM_VER:-2.4.134}
ZLIB_VER=${ZLIB_VER:-1.4}
EXPAT_VER=${EXPAT_VER:-2.11.0}
SDK=${SDK:-35}
TC="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
CROSS="$TC/bin/aarch64-linux-android${SDK}-clang"
CROSSXX="$TC/bin/aarch64-linux-android${SDK}-clang++"
READELF="$TC/bin/llvm-readelf"
MESAB="$BUILD/mesa-build"
SRC="$BUILD/mesa-src"
DEPS="$MESAB/prefix-$MESA_VER"
HOST_TOOLS="$MESAB/host-tools-prefix"
HOST_DEPS="$MESAB/host-deps"
PREFIX="$MESAB/prefix-$MESA_VER-android"
BDIR="$MESAB/build-$MESA_VER-android"
CCACHE_DIR=${CCACHE_DIR:-"$MESAB/.ccache"}
OUT="$BUILD/mesa-android-bundle"
DEST="$OUT/lib64/egl"
SHIM="$ROOT/device/nikel/graphics/mesa-android-shim"
AOSP="$ROOT/AOSP"
AOSP_NW="$AOSP/frameworks/native/libs/nativewindow/include"
AOSP_NB="$AOSP/frameworks/native/libs/nativebase/include"
AOSP_STUB="$AOSP/external/mesa3d/include/android_stub"

[ -x "$CROSS" ] || { echo "missing $CROSS" >&2; exit 1; }
[ -d "$MESAB/mesa-$MESA_VER" ] || {
	echo "missing $MESAB/mesa-$MESA_VER (run build-mesa.sh once)" >&2; exit 1; }
[ -d "$DEPS/lib/pkgconfig" ] || {
	echo "missing $DEPS (run build-mesa.sh once)" >&2; exit 1; }
[ -x "$HOST_TOOLS/bin/mesa_clc" ] || {
	echo "missing native host CLC tools in $HOST_TOOLS (run build-mesa.sh once)" >&2; exit 1; }
[ -f "$AOSP_STUB/system/graphics.h" ] || {
	echo "missing AOSP android_stub headers" >&2; exit 1; }
[ -f "$SHIM/nativewindow_stub.cpp" ] || {
	echo "missing $SHIM" >&2; exit 1; }

# Android platform sources need the AOSP nativewindow/system headers and the
# Mesa android_stub headers.  Keep the AOSP nativewindow copy first so its
# system/window.h wins over the older stub.
INC="-I$AOSP_NW -I$AOSP_NB -I$AOSP_STUB -I$SHIM"

# Use our cutils/hardware/nativewindow shims instead of Mesa's minimal stubs.
cp -f "$SHIM/cutils_stub.cpp" "$MESAB/mesa-$MESA_VER/src/android_stub/cutils_stub.cpp"
cp -f "$SHIM/hardware_stub.cpp" "$MESAB/mesa-$MESA_VER/src/android_stub/hardware_stub.cpp"
cp -f "$SHIM/nativewindow_stub.cpp" "$MESAB/mesa-$MESA_VER/src/android_stub/nativewindow_stub.cpp"
# Mesa's bundled android_stub headers predate ANativeWindowQuery and the
# modern ANativeWindow struct.  Use the AOSP snapshot for these files.
cp -f "$AOSP_NW/system/window.h" \
	"$MESAB/mesa-$MESA_VER/include/android_stub/system/window.h"
cp -f "$AOSP_NW/android/native_window.h" \
	"$MESAB/mesa-$MESA_VER/include/android_stub/android/native_window.h"
mkdir -p "$MESAB/mesa-$MESA_VER/include/android_stub/apex"
cp -f "$AOSP_NW/vndk/hardware_buffer.h" \
	"$MESAB/mesa-$MESA_VER/include/android_stub/vndk/hardware_buffer.h"
cp -f "$AOSP_NW/apex/window.h" \
	"$MESAB/mesa-$MESA_VER/include/android_stub/apex/window.h"
for h in data_space.h hardware_buffer.h hdr_metadata.h rect.h; do
	[ -f "$AOSP_NW/android/$h" ] && \
		cp -f "$AOSP_NW/android/$h" \
			"$MESAB/mesa-$MESA_VER/include/android_stub/android/$h"
done
# Link the android stub libraries into libEGL statically; --exclude-libs
# below keeps their symbols from interposing on the system's libs.
sed -i 's/shared_library(/static_library(/' \
	"$MESAB/mesa-$MESA_VER/src/android_stub/meson.build"

# Panfrost fence-fd fdsan fix: Android's fdsan owns fd 0..2, so sync-file
# exports and the accumulated in_sync_fd are pushed above fd 2 and their
# closes guarded.  Required for SurfaceFlinger/bootanim on this kernel.
if ! grep -qs panfrost_sanitize_fence_fd \
	"$MESAB/mesa-$MESA_VER/src/gallium/drivers/panfrost/pan_fence.h"; then
	echo "==> applying panfrost fence-fd fdsan patch"
	patch -p1 -N -s -d "$MESAB/mesa-$MESA_VER" \
		< "$SHIM/panfrost-fence-fd.patch"
fi

# Native host tools (mesa_clc etc.) need LLVM/SPIRV/clang from host-deps when
# meson runs them as build-time custom commands.
export PATH="$HOST_DEPS/bin:$HOST_TOOLS/bin:$PATH"
export LD_LIBRARY_PATH="$HOST_DEPS/root/usr/lib/x86_64-linux-gnu:/lib/x86_64-linux-gnu"

cd "$MESAB"
rm -rf "$BDIR" "$PREFIX" "$OUT"
mkdir -p "$DEST" "$OUT/bin"

cat > cross-android-egl.txt <<CROSSEOF
[binaries]
c = '$CROSS'
cpp = '$CROSSXX'
ar = '$TC/bin/llvm-ar'
strip = '$TC/bin/llvm-strip'
pkg-config = 'pkg-config'
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
[properties]
needs_exe_wrapper = false
CROSSEOF

# zlib/libdrm/expat for the Android target come from the build-mesa.sh prefix
# (unversioned libraries, SONAME libdrm.so / libexpat.so).
export PKG_CONFIG_LIBDIR="$DEPS/lib/pkgconfig"
export PKG_CONFIG_PATH=
# -Dexpat=disabled: Android drops expat, and xmlconfig is disabled.
meson setup "$BDIR" "mesa-$MESA_VER" --cross-file cross-android-egl.txt \
	--prefix="$PREFIX" --libdir=lib --buildtype=release \
	-Dc_args="$INC" -Dcpp_args="$INC" \
	-Dplatforms=android -Dplatform-sdk-version="$SDK" \
	-Dgallium-drivers=panfrost -Dvulkan-drivers= -Dgbm=disabled \
	-Dglx=disabled -Degl=enabled -Dgles1=enabled -Dgles2=enabled \
	-Dopengl=true -Dglvnd=disabled -Dllvm=disabled \
	-Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled \
	-Dvalgrind=disabled -Dlibunwind=disabled -Dgallium-va=disabled \
	-Dgallium-rusticl=false -Dbuild-tests=false -Dandroid-stub=true \
	-Dandroid-libbacktrace=disabled -Dandroid-strict=false \
	-Dmesa-clc=system -Dprecomp-compiler=system
ninja -C "$BDIR" -j"${JOBS:-4}" install

# Collect the Android vendor EGL/GLES stack.  Mesa 25.3.6 has no separate
# libglapi.so (glapi is static inside libgallium_dri.so).
cp -L "$PREFIX/lib/libEGL.so" "$DEST/libEGL_mt6797.so"
cp -L "$PREFIX/lib/libGLESv1_CM.so" "$DEST/libGLESv1_CM_mt6797.so"
cp -L "$PREFIX/lib/libGLESv2.so" "$DEST/libGLESv2_mt6797.so"
cp -L "$PREFIX/lib/libgallium_dri.so" "$DEST/libgallium-$MESA_VER.so"
cp -L "$DEPS/lib/libdrm.so" "$DEST/libdrm.so"
cp -L "$DEPS/lib/libexpat.so" "$DEST/libexpat.so"
cp -L "$MESAB/zlib-shared-$ZLIB_VER/libz.so.$ZLIB_VER" \
	"$DEST/libz.so.$ZLIB_VER"
cp -L "$TC/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" \
	"$DEST/libc++_shared.so"
"$TC/bin/llvm-strip" --strip-unneeded "$DEST/libc++_shared.so" 2>/dev/null || true

ln -sf libEGL_mt6797.so "$DEST/libEGL.so.1"
ln -sf libEGL.so.1 "$DEST/libEGL.so"
ln -sf libGLESv1_CM_mt6797.so "$DEST/libGLESv1_CM.so.1"
ln -sf libGLESv1_CM_mt6797.so "$DEST/libGLESv1_CM.so"
ln -sf libGLESv2_mt6797.so "$DEST/libGLESv2.so.2"
ln -sf libGLESv2_mt6797.so "$DEST/libGLESv2.so"
ln -sf "libgallium-$MESA_VER.so" "$DEST/libgallium_dri.so"
ln -sf libdrm.so "$DEST/libdrm.so.2"
ln -sf libexpat.so "$DEST/libexpat.so.1"
ln -sf "libz.so.$ZLIB_VER" "$DEST/libz.so.1"
ln -sf "libz.so.$ZLIB_VER" "$DEST/libz.so"

"$CROSS" -O2 -I"$PREFIX/include" -I"$AOSP_NW" -I"$AOSP_STUB" \
	-o "$OUT/bin/egl-display-test" \
	"$ROOT/device/nikel/graphics/tests/egl-display-test.c" \
	-L"$DEST" -lEGL -lGLESv2 -lm

echo "built $OUT"
echo "== NEEDED/SONAME =="
for f in libEGL_mt6797.so libGLESv1_CM_mt6797.so libGLESv2_mt6797.so \
	 "libgallium-$MESA_VER.so" libdrm.so libexpat.so libz.so.$ZLIB_VER; do
	echo "-- $f"
	"$READELF" -d "$DEST/$f" | grep -E 'NEEDED|SONAME' || true
done
echo "== layout =="
find "$DEST" -maxdepth 1 -type f | wc -l
find "$DEST" -maxdepth 1 -type l | wc -l
ls -lh "$DEST" "$OUT/bin"
