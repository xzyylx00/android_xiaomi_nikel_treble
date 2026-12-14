/*
 * Minimal ABI declarations for the libui entry points used by the tests.
 *
 * We deliberately do NOT include the platform ui/*.h headers: they pull in
 * HIDL-generated headers and platform libc++/libbase internals.  These
 * declarations match the exported symbols of /system/lib64/libui.so
 * (verified with llvm-nm -D):
 *   android::GraphicBufferAllocator::allocate(unsigned,unsigned,int,unsigned,
 *       unsigned long, native_handle const**, unsigned*, std::string)
 *   android::GraphicBufferAllocator::free(native_handle const*)
 *   android::GraphicBufferMapper::preloadHal()
 *
 * Mapping is done through the mapper V5 stable-C API directly (the same
 * AIMapper object libui uses internally), because GraphicBufferMapper's
 * singleton accessor is inline/private and not exported.
 */

#pragma once

#include <stdint.h>

#include <string>

#include <cutils/native_handle.h>

namespace android {

using status_t = int32_t;

using PixelFormat = int32_t;
constexpr PixelFormat PIXEL_FORMAT_RGBA_8888 = 1;
constexpr PixelFormat PIXEL_FORMAT_RGBX_8888 = 2;
constexpr PixelFormat PIXEL_FORMAT_YCbCr_420_888 = 35;

// Layout-compatible with android::Rect (four int32_t, inherited from ARect).
struct Rect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;

    Rect() : left(0), top(0), right(0), bottom(0) {}
    Rect(int32_t w, int32_t h) : left(0), top(0), right(w), bottom(h) {}
    Rect(int32_t l, int32_t t, int32_t r, int32_t b) : left(l), top(t), right(r), bottom(b) {}
};

// Multiple-inheritance is not involved here; Singleton only needs the name.
template <typename T>
class Singleton {
  public:
    static T& getInstance();
};

class GraphicBufferAllocator {
  public:
    static GraphicBufferAllocator& get() {
        return Singleton<GraphicBufferAllocator>::getInstance();
    }

    status_t allocate(uint32_t width, uint32_t height, PixelFormat format, uint32_t layerCount,
                      uint64_t usage, buffer_handle_t* outHandle, uint32_t* outStride,
                      std::string requestorName);
    status_t free(buffer_handle_t handle);
};

class GraphicBufferMapper {
  public:
    // Forces libui to resolve the allocator suffix, dlopen
    // /vendor/lib64/hw/mapper.<suffix>.so and instantiate its Gralloc5Mapper.
    static void preloadHal();
};

}  // namespace android
