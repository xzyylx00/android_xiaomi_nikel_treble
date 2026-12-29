#!/bin/sh
# Build Mesa's Panfrost GLES stack for Android aarch64 and the offscreen
# gpu-gles test.  Host-side only; binaries stay under build-gpu/.
#
# Versions are parameterised (MESA_VER / LIBDRM_VER / ZLIB_VER / EXPAT_VER).
# Since Mesa 25.1 the Panfrost Gallium driver embeds OpenCL shaders and needs
# Mesa's own CLC/precompiler tools at build time (mesa_clc, vtn_bindgen2,
# panfrost_compile).  This script builds those natively once (host LLVM 19 +
# SPIRV-LLVM-Translator + SPIRV-Tools + libclc, fetched as Debian packages
# into build-gpu/mesa-build/host-deps/) and then cross-builds the Android
# target with -Dmesa-clc=system -Dprecomp-compiler=system.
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
PREFIX="$BUILD/mesa-build/prefix-$MESA_VER"
SRC="$BUILD/mesa-src"
MESAB="$BUILD/mesa-build"
HOST_TOOLS="$MESAB/host-tools-prefix"
HOST_DEPS="$MESAB/host-deps"
SHIM="$ROOT/device/nikel/graphics/mesa-android-shim"

[ -x "$CROSS" ] || { echo "missing $CROSS" >&2; exit 1; }
for f in "mesa-$MESA_VER.tar.xz" "libdrm-$LIBDRM_VER.tar.xz" \
	 "zlib-$ZLIB_VER.tar.gz" "expat-$EXPAT_VER.tar.xz"; do
	[ -f "$SRC/$f" ] || {
		echo "missing $f in $SRC" >&2; exit 1; }
done

mkdir -p "$MESAB" "$BUILD/bundle/lib64/egl" "$BUILD/bundle/bin"
cd "$MESAB"
[ -d "zlib-$ZLIB_VER" ] || tar xf "$SRC/zlib-$ZLIB_VER.tar.gz"
[ -d "libdrm-$LIBDRM_VER" ] || tar xf "$SRC/libdrm-$LIBDRM_VER.tar.xz"
[ -d "expat-$EXPAT_VER" ] || tar xf "$SRC/expat-$EXPAT_VER.tar.xz"
[ -d "mesa-$MESA_VER" ] || tar xf "$SRC/mesa-$MESA_VER.tar.xz"

# --- Native host tools for Mesa's CLC / precompiler (Mesa >= 25.1 panfrost) ---
# mesa_clc needs LLVM (config-tool lookup via llvm-config), clang-cpp, the
# clang OpenCL headers, libLLVMSPIRVLib, SPIRV-Tools, and libclc; vtn_bindgen2
# and panfrost_compile are plain Mesa host tools.  The debs are unpacked into
# host-deps/root; the host's installed libLLVM19 runtime is reused.
if [ ! -x "$HOST_TOOLS/bin/mesa_clc" ]; then
	echo "==> bootstrapping native CLC host tools (LLVM 19 debs -> host-deps)"
	mkdir -p "$HOST_DEPS/debs" "$HOST_DEPS/root" "$HOST_DEPS/bin" "$HOST_DEPS/lib" "$HOST_DEPS/pc"
	( cd "$HOST_DEPS/debs" && \
	  apt-get download llvm-19 llvm-19-dev llvm-19-runtime llvm-19-linker-tools \
		llvm-19-tools libclang-19-dev libclang-common-19-dev libclang-cpp19 \
		libclang-cpp19-dev libllvmspirvlib-19-dev libllvmspirvlib19.1 \
		llvm-spirv-19 libclc-19 libclc-19-dev spirv-tools spirv-headers >/dev/null 2>&1 ) || {
		echo "apt-get download failed; install/keep the host LLVM 19 deps under" >&2
		echo "$HOST_DEPS and retry" >&2; exit 1; }
	for d in "$HOST_DEPS"/debs/*.deb; do dpkg-deb -x "$d" "$HOST_DEPS/root"; done
	R="$HOST_DEPS/root"
	# LLVM runtime comes from the installed libllvm19 (same 19.1.x ABI).
	ln -sfn /lib/x86_64-linux-gnu/libLLVM.so.19.1 "$R/usr/lib/x86_64-linux-gnu/libLLVM.so.19.1"
	ln -sfn /lib/x86_64-linux-gnu/libLLVM-19.so "$R/usr/lib/x86_64-linux-gnu/libLLVM-19.so"
	ln -sfn ../../x86_64-linux-gnu/libLLVM.so.19.1 "$R/usr/lib/llvm-19/lib/libLLVM-19.so"
	ln -sfn "$R/usr/lib/llvm-19/bin/llvm-config" "$HOST_DEPS/bin/llvm-config"
	ln -sfn "$R/usr/lib/x86_64-linux-gnu/libLLVMSPIRVLib.so.19.1" "$HOST_DEPS/lib/libLLVMSPIRVLib.so.19.1"
	ln -sfn libLLVMSPIRVLib.so.19.1 "$HOST_DEPS/lib/libLLVMSPIRVLib.so"
	# mesa_clc finds the clang resource dir relative to libclang-cpp; give it
	# the usual layouts (clang/19/include) next to the library.
	INC="$R/usr/lib/llvm-19/lib/clang/19/include"
	for d in "$R/usr/lib/clang/19" "$R/usr/lib/x86_64-linux-gnu/clang/19" \
		 "$R/usr/lib/llvm-19/clang/19"; do
		mkdir -p "$d"; ln -sfn "$INC" "$d/include"
	done
	cat > "$HOST_DEPS/pc/libclc.pc" <<EOF
includedir=$R/usr/include
libexecdir=$R/usr/lib/clc

Name: libclc
Description: Library requirements of the OpenCL C programming language
Version: 0.2.0
Cflags: -I\${includedir}
Libs: -L\${libexecdir}
EOF
	cat > "$HOST_DEPS/pc/LLVMSPIRVLib.pc" <<EOF
prefix=$R/usr
exec_prefix=\${prefix}
libdir=$R/usr/lib/x86_64-linux-gnu
includedir=$R/usr/include

Name: LLVMSPIRVLib
Description: LLVM/SPIR-V bi-directional translator
Version: 19.1.0.0
URL: https://github.com/KhronosGroup/SPIRV-LLVM-Translator

Libs: -L\${libdir} -lLLVMSPIRVLib
Cflags: -I\${includedir}
EOF
	cat > "$HOST_DEPS/pc/SPIRV-Tools.pc" <<EOF
prefix=$R/usr
exec_prefix=\${prefix}
libdir=$R/usr/lib/x86_64-linux-gnu
includedir=$R/usr/include

Name: SPIRV-Tools
Description: Tools for SPIR-V
Version: 2025.1.1
URL: https://github.com/KhronosGroup/SPIRV-Tools

Libs: -L\${libdir} -lSPIRV-Tools-opt -lSPIRV-Tools -lSPIRV-Tools-link
Cflags: -I\${includedir}
EOF
	cat > "$HOST_DEPS/pc/SPIRV-Headers.pc" <<EOF
includedir=$R/usr/include

Name: SPIRV-Headers
Description: Header files from the SPIR-V registry
Version: 1.5.5
Requires:
Libs:
Cflags: -I\${includedir}
EOF
	# host libdrm (system) for the native tools
	cp -f /usr/lib/x86_64-linux-gnu/pkgconfig/libdrm.pc "$HOST_DEPS/pc/libdrm.pc"
	# Expand the '@@' placeholder-free absolute paths already written.
	(
	  export PATH="$HOST_DEPS/bin:$PATH"
	  export LD_LIBRARY_PATH="$R/usr/lib/x86_64-linux-gnu:/lib/x86_64-linux-gnu"
	  export PKG_CONFIG_LIBDIR="$HOST_DEPS/pc"
	  export PKG_CONFIG_PATH=
	  rm -rf build-host-tools
	  meson setup build-host-tools "mesa-$MESA_VER" \
		--prefix="$HOST_TOOLS" --libdir=lib --buildtype=release \
		-Dplatforms= -Dgallium-drivers= -Dvulkan-drivers= \
		-Dglx=disabled -Dgbm=disabled -Degl=disabled \
		-Dgles1=disabled -Dgles2=disabled -Dopengl=false \
		-Dllvm=enabled -Dshared-llvm=enabled \
		-Dmesa-clc=enabled -Dinstall-mesa-clc=true \
		-Dprecomp-compiler=enabled -Dinstall-precomp-compiler=true \
		-Dtools=panfrost -Dgallium-rusticl=false -Dzstd=disabled \
		-Dxmlconfig=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
		-Dbuild-tests=false -Dandroid-stub=false >/dev/null
	  ninja -C build-host-tools -j"${JOBS:-$(nproc)}" >/dev/null
	  ninja -C build-host-tools install >/dev/null
	)
fi
[ -x "$HOST_TOOLS/bin/mesa_clc" ] || { echo "host tools build failed" >&2; exit 1; }
export PATH="$HOST_DEPS/bin:$HOST_TOOLS/bin:$PATH"
export LD_LIBRARY_PATH="$HOST_DEPS/root/usr/lib/x86_64-linux-gnu:/lib/x86_64-linux-gnu"

# --- Panfrost fence-fd fdsan fix (Android): sanitize exported sync fds > 2 ---
if ! grep -qs panfrost_sanitize_fence_fd "mesa-$MESA_VER/src/gallium/drivers/panfrost/pan_fence.h"; then
	echo "==> applying panfrost fence-fd fdsan patch"
	patch -p1 -N -s -d "mesa-$MESA_VER" < "$SHIM/panfrost-fence-fd.patch"
fi

# libdrm/expat use host_machine.system = 'android' so meson emits the
# unversioned Android DSO names (libdrm.so, SONAME libdrm.so) for the sublibs.
cat > cross-android-deps.txt <<CROSSEOF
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
# Mesa's "host-ish" panfrost GLES stack (surfaceless/drm, no Android shims)
# keeps system = 'linux'.
cat > cross-android.txt <<CROSSEOF
[binaries]
c = '$CROSS'
cpp = '$CROSSXX'
ar = '$TC/bin/llvm-ar'
strip = '$TC/bin/llvm-strip'
pkg-config = 'pkg-config'
[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
[properties]
needs_exe_wrapper = false
CROSSEOF

mkdir -p stub/cutils
printf '%s\n' \
	'#pragma once' \
	'#define ATRACE_TAG_GRAPHICS 0' \
	'static inline void atrace_begin(int t, const char *n){(void)t;(void)n;}' \
	'static inline void atrace_end(int t){(void)t;}' > stub/cutils/trace.h

# zlib: static into the deps prefix (Mesa links it into libgallium), plus a
# shared build kept in zlib-shared-<ver>/ for the bundles.
if [ ! -f "$PREFIX/lib/libz.a" ]; then
	echo "==> building zlib $ZLIB_VER"
	rm -rf "zlib-build-$ZLIB_VER"
	cp -a "zlib-$ZLIB_VER" "zlib-build-$ZLIB_VER"
	( cd "zlib-build-$ZLIB_VER" && CHOST=aarch64-linux-android CC="$CROSS" \
		AR="$TC/bin/llvm-ar" RANLIB="$TC/bin/llvm-ranlib" \
		./configure --static --prefix="$PREFIX" >/dev/null && \
	  make -j"${JOBS:-$(nproc)}" >/dev/null && make install >/dev/null )
fi
if [ ! -f "zlib-build-$ZLIB_VER/libz.so.$ZLIB_VER" ]; then
	echo "==> building shared zlib $ZLIB_VER"
	rm -rf "zlib-shared-$ZLIB_VER"
	cp -a "zlib-$ZLIB_VER" "zlib-shared-$ZLIB_VER"
	( cd "zlib-shared-$ZLIB_VER" && CHOST=aarch64-linux-android CC="$CROSS" \
		AR="$TC/bin/llvm-ar" RANLIB="$TC/bin/llvm-ranlib" \
		./configure --prefix="$MESAB/zlib-prefix-$ZLIB_VER" >/dev/null && \
	  make -j"${JOBS:-$(nproc)}" >/dev/null )
fi

# libdrm for Android (unversioned libdrm.so on Android, SONAME libdrm.so)
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
export PKG_CONFIG_PATH=
echo "==> building libdrm $LIBDRM_VER"
rm -rf build-drm
meson setup build-drm "libdrm-$LIBDRM_VER" --cross-file cross-android-deps.txt \
	--prefix="$PREFIX" --libdir=lib --buildtype=release -Dtests=false \
	-Dman-pages=disabled -Dintel=disabled -Dradeon=disabled -Damdgpu=disabled \
	-Dnouveau=disabled -Dvmwgfx=disabled -Dcairo-tests=disabled >/dev/null
ninja -C build-drm -j"${JOBS:-$(nproc)}" install >/dev/null

# expat for Android (CMake; shared, SONAME libexpat.so) -- used by the
# Android bundles for parity with the 24.3.4 layout.  Mesa itself is built
# with -Dexpat=disabled (xmlconfig is disabled and Android drops expat).
if [ ! -f "$PREFIX/lib/libexpat.so" ]; then
	echo "==> building expat $EXPAT_VER"
	rm -rf "build-expat-$EXPAT_VER"
	mkdir -p "build-expat-$EXPAT_VER"
	( cd "build-expat-$EXPAT_VER" && \
	  cmake "../expat-$EXPAT_VER" \
		-DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
		-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM="android-$SDK" \
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
		-DCMAKE_INSTALL_LIBDIR=lib -DEXPAT_SHARED_LIBS=ON \
		-DEXPAT_BUILD_TOOLS=OFF -DEXPAT_BUILD_EXAMPLES=OFF \
		-DEXPAT_BUILD_TESTS=OFF -DEXPAT_BUILD_DOCS=OFF \
		-DEXPAT_ENABLE_INSTALL=ON >/dev/null && \
	  make -j"${JOBS:-$(nproc)}" >/dev/null && make install >/dev/null )
fi

echo "==> building Mesa $MESA_VER (host-ish panfrost GLES)"
rm -rf build-mesa
meson setup build-mesa "mesa-$MESA_VER" --cross-file cross-android.txt \
	--prefix="$PREFIX" --libdir=lib --buildtype=release \
	-Dc_args="-U__ANDROID__ -I$MESAB/stub" \
	-Dcpp_args="-U__ANDROID__ -I$MESAB/stub" \
	-Dplatforms= -Dgallium-drivers=panfrost -Dvulkan-drivers= \
	-Dglx=disabled -Dgbm=enabled -Degl=enabled -Dgles1=disabled \
	-Dgles2=enabled -Dopengl=true -Dglvnd=disabled -Dllvm=disabled \
	-Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled \
	-Dmesa-clc=system -Dprecomp-compiler=system \
	-Dvalgrind=disabled -Dlibunwind=disabled -Dgallium-va=disabled \
	-Dgallium-rusticl=false -Dbuild-tests=false >/dev/null
ninja -C build-mesa -j"${JOBS:-$(nproc)}" install >/dev/null

DEST="$BUILD/bundle/lib64/egl"
rm -rf "$BUILD/bundle"
mkdir -p "$DEST" "$BUILD/bundle/bin"
cp -L "$PREFIX/lib/libEGL.so.1.0.0" "$DEST/libEGL_mesa.so"
cp -L "$PREFIX/lib/libGLESv2.so.2.0.0" "$DEST/libGLESv2_mesa.so"
cp -L "$PREFIX/lib/libgallium-$MESA_VER.so" "$DEST/"
cp -L "$PREFIX/lib/libgbm.so.1.0.0" "$DEST/"
# libdrm is unversioned on Android; keep the libdrm.so.2 symlink for tests.
cp -L "$PREFIX/lib/libdrm.so" "$DEST/libdrm.so.2"
cp -L "$MESAB/zlib-shared-$ZLIB_VER/libz.so.$ZLIB_VER" "$DEST/"
cp -L "$PREFIX/lib/libexpat.so" "$DEST/"
cp -L "$TC/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$DEST/"
"$TC/bin/llvm-strip" --strip-unneeded "$DEST/libc++_shared.so" 2>/dev/null || true
chmod 0755 "$DEST/libexpat.so" "$DEST/libz.so.$ZLIB_VER" "$DEST/libc++_shared.so"
ln -sf libEGL_mesa.so "$DEST/libEGL.so.1"
ln -sf libEGL.so.1 "$DEST/libEGL.so"
ln -sf libGLESv2_mesa.so "$DEST/libGLESv2.so.2"
ln -sf libGLESv2.so.2 "$DEST/libGLESv2.so"
ln -sf "libgallium-$MESA_VER.so" "$DEST/libgallium_dri.so"
ln -sf libgbm.so.1.0.0 "$DEST/libgbm.so.1"
ln -sf libdrm.so.2 "$DEST/libdrm.so"
ln -sf "libz.so.$ZLIB_VER" "$DEST/libz.so.1"
ln -sf "libz.so.$ZLIB_VER" "$DEST/libz.so"
ln -sf libexpat.so "$DEST/libexpat.so.1"

"$CROSS" -O2 -I"$PREFIX/include" -o "$BUILD/bundle/bin/gpu-gles" \
	"$ROOT/device/nikel/graphics/tests/gpu-gles.c" \
	-L"$DEST" -lEGL -lGLESv2 -lm
echo "built $BUILD/bundle"
