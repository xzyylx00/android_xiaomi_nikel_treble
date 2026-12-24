#!/bin/sh
# Build SwiftShader's arm64 Android Vulkan implementation from the AOSP tree
# with the NDK.  Source-only; binaries stay under build-gpu/.
#
# Requires: AOSP/external/swiftshader, Android NDK r27+, cmake (>=3.13; CMake 4
# needs the policy override below), ninja, python3.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
AOSP=${AOSP:-"$ROOT/AOSP"}
S="$AOSP/external/swiftshader"
NDK=${ANDROID_NDK_HOME:?set ANDROID_NDK_HOME}
CMAKE=${CMAKE:-cmake}
BUILD=${BUILD:-"$ROOT/build-gpu/swiftshader-build"}
PATCHES="$ROOT/device/nikel/graphics/swiftshader-patches"

[ -d "$S" ] || { echo "missing $S" >&2; exit 1; }
[ -x "$NDK/build/cmake/android.toolchain.cmake" ] || { echo "bad NDK" >&2; exit 1; }

# 1. AOSP headers the NDK does not provide.
mkdir -p "$S/include/vulkan" "$S/include/hardware" "$S/include/vndk"
cp "$AOSP/frameworks/native/vulkan/include/vulkan/vk_android_native_buffer.h" \
   "$S/include/vulkan/"
cp "$AOSP/hardware/libhardware/include/hardware/hardware.h" "$S/include/hardware/"
cp "$AOSP/frameworks/native/vulkan/include/hardware/hwvulkan.h" "$S/include/hardware/"
cp "$AOSP/frameworks/native/libs/nativewindow/include/vndk/hardware_buffer.h" \
   "$S/include/vndk/"
# SwiftShader's own Android stubs (cutils/native_handle.h, android/*, ...).
cp -rn "$S/include/Android/." "$S/include/"

# 2. Apply the patches (full-file replacements kept in the repo).
cp "$PATCHES/CMakeLists.txt" "$S/CMakeLists.txt"
cp "$PATCHES/src/Vulkan/CMakeLists.txt" "$S/src/Vulkan/CMakeLists.txt"
cp "$PATCHES/src/Vulkan/VkImage.cpp" "$S/src/Vulkan/VkImage.cpp"
cp "$PATCHES/src/Vulkan/libVulkan.cpp" "$S/src/Vulkan/libVulkan.cpp"

# 3. commit.h (the AOSP build generates it with a genrule).
python3 "$S/src/commit_id.py" gen "$S/src/Vulkan/commit.h"

# 4. Configure + build.
rm -rf "$BUILD"
"$CMAKE" -S "$S" -B "$BUILD" -G Ninja \
	-DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
	-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-35 \
	-DCMAKE_BUILD_TYPE=Release -DSWIFTSHADER_BUILD_TESTS=OFF \
	-DSWIFTSHADER_BUILD_BENCHMARKS=OFF -DSWIFTSHADER_WARNINGS_AS_ERRORS=OFF \
	-DCMAKE_POLICY_VERSION_MINIMUM=3.5
ninja -C "$BUILD" -j"${JOBS:-2}" vk_swiftshader

OUT="$ROOT/build-gpu/swiftshader-bundle"
rm -rf "$OUT"; mkdir -p "$OUT"
cp "$BUILD/libvk_swiftshader.so" "$OUT/"
cp "$BUILD/Android/libvulkan.so" "$OUT/libvulkan.so"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-debug \
	"$OUT/libvk_swiftshader.so"
cat > "$OUT/vk_swiftshader_icd.json" <<'JSON'
{ "file_format_version": "1.0.0",
  "ICD": { "library_path": "./libvk_swiftshader.so", "api_version": "1.1.0" } }
JSON

# With __ANDROID__ the built library is itself the hwvulkan HAL module
# (VkGetProcAddress.cpp defines HAL_MODULE_INFO_SYM), so it is deployed
# directly under the vendor driver name.
cp "$BUILD/libvk_swiftshader.so" "$OUT/vulkan.mt6797.so"
echo "built $OUT"
