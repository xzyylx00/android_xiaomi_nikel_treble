/*
 * nikel gralloc handle layout, shared by allocator and mapper.
 *
 * native_handle_t layout:
 *   numFds  = 1
 *   data[0] = dmabuf fd (as allocated from /dev/dma_heap/system)
 *   data[1..] = ints below (9 ints)
 *
 * This matches the shared contract used by the Mesa/Panfrost Android EGL
 * test: numFds=1, data[0]=fd and stride carried in PIXELS.
 *
 * NOTE: this private header is what the mapper reads; libui itself never
 * parses the handle, it only forwards it to the mapper HAL.
 */

#ifndef NIKEL_GRALLOC_HANDLE_H_
#define NIKEL_GRALLOC_HANDLE_H_

#include <cstdint>

#include <cutils/native_handle.h>

namespace nikel::gralloc {

// 'N' 'K' 'G' 'B' -- identifies a nikel gralloc handle.
constexpr uint32_t kHandleMagic = 0x314c4b4eu;  // 'NKL1' composer contract
constexpr int32_t kHandleVersion = 1;

constexpr int kNumFds = 1;
constexpr int kNumInts = 11;

enum IntIndex : int {
    INT_MAGIC = 0,
    INT_VERSION = 1,
    INT_WIDTH = 2,
    INT_HEIGHT = 3,
    INT_FORMAT = 4,
    INT_STRIDE_PX = 5,
    INT_USAGE_LO = 6,
    INT_USAGE_HI = 7,
    INT_SIZE = 8,
    INT_ID = 9,
    INT_LAYER_COUNT = 10,
};

static_assert(kNumInts == 11, "update the handle documentation when changing kNumInts");

// Pixel formats we support at the moment.
constexpr int32_t kFormatRgba8888 = 1; // HAL_PIXEL_FORMAT_RGBA_8888
constexpr int32_t kFormatRgbx8888 = 2; // HAL_PIXEL_FORMAT_RGBX_8888
constexpr int32_t kFormatRgbaFp16 = 0x16; // HAL_PIXEL_FORMAT_RGBA_FP16
constexpr int32_t kFormatImplementationDefined = 0x22; // HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED
constexpr int32_t kFormatBlob = 33; // HAL_PIXEL_FORMAT_BLOB
constexpr int32_t kFormatYcbcr420888 = 35; // HAL_PIXEL_FORMAT_YCBCR_420_888
constexpr int32_t kFormatYv12 = 0x32315659; // HAL_PIXEL_FORMAT_YV12 ('Y','V','1','2')

inline int32_t bytesPerPixel(int32_t format) {
    if (format == kFormatRgba8888 || format == kFormatRgbx8888 ||
        format == kFormatImplementationDefined)
        return 4;
    if (format == kFormatRgbaFp16) return 8;
    /* Planar YUV420 is 1.5 bytes/pixel; round up to 2 so the Y/Cb/Cr planes
     * always fit without a separate 3/2 size calculation.  YV12 has the same
     * 1.5 B/px layout (Y plane followed by V and U), so it uses the same
     * rounding.
     *
     * NOTE: YV12 support here is experimental and unused by the shipped
     * playback stack.  The RGBA Codec2 AVC/HEVC decoders allocate RGBA
     * (Surface) or YCBCR_420_888 (ByteBuffer) blocks; the YV12 path (added
     * to test the stock YV12 decoders) made SurfaceFlinger/RenderEngine fail
     * to import the layer and was rolled back.  VP8/VP9/MPEG4 use VLC.
     */
    if (format == kFormatYcbcr420888 || format == kFormatYv12) return 2;
    if (format == kFormatBlob) return 1;
    return 0;
}

inline int32_t alignStridePixels(int32_t width) {
    // 16-pixel (64-byte for RGBA) row alignment, common for display buffers.
    return (width + 15) & ~15;
}

// Explicit accessors (avoid unaligned aliasing).
inline int32_t intAt(const native_handle_t* h, int index) {
    return h->data[kNumFds + index];
}

inline uint64_t usageAt(const native_handle_t* h) {
    uint64_t lo = static_cast<uint32_t>(intAt(h, INT_USAGE_LO));
    uint64_t hi = static_cast<uint32_t>(intAt(h, INT_USAGE_HI));
    return lo | (hi << 32);
}

inline void setUsage(native_handle_t* h, uint64_t usage) {
    h->data[kNumFds + INT_USAGE_LO] = static_cast<int32_t>(usage & 0xffffffffu);
    h->data[kNumFds + INT_USAGE_HI] = static_cast<int32_t>(usage >> 32);
}

inline bool isValid(const native_handle_t* h) {
    return h != nullptr && h->numFds >= kNumFds && h->numInts >= kNumInts &&
           h->data[kNumFds + INT_MAGIC] == static_cast<int32_t>(kHandleMagic) &&
           h->data[kNumFds + INT_VERSION] == kHandleVersion;
}

}  // namespace nikel::gralloc

#endif  // NIKEL_GRALLOC_HANDLE_H_
