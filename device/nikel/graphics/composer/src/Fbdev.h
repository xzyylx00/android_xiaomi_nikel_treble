/*
 * Copyright (C) 2026 The nikel project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef ANDROID_HWC_FBDEV_H
#define ANDROID_HWC_FBDEV_H

#include <cstddef>
#include <cstdint>

#include <cutils/native_handle.h>

#include "Common.h"

namespace aidl::android::hardware::graphics::composer3::impl {

// A /dev/fb0 opened with FBIOGET_VSCREENINFO/FBIOGET_FSCREENINFO and
// optionally mmap()ed for CPU presentation.
struct FbdevInfo {
    int fd = -1;
    uint8_t* map = nullptr;
    size_t mapSize = 0;

    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;  // bytes per line
    uint32_t bpp = 0;
    uint32_t dpiX = 0;
    uint32_t dpiY = 0;
    // Physical identity of the framebuffer, logged so the first-stage RDMA
    // programming can be checked against the buffer the composer writes.
    unsigned long smemStart = 0;
    uint32_t smemLen = 0;
    uint32_t xoffset = 0;
    uint32_t yoffset = 0;
};

// Opens /dev/fb0 and fills `info`.  When `map` is true the framebuffer is
// mmap()ed read/write as well.  On success info->fd owns the descriptor (and
// info->map when mapped) until FbdevClose().
HWC3::Error FbdevOpen(FbdevInfo* info, bool map);

void FbdevClose(FbdevInfo* info);

// The nikel allocator/mapper/composer contract uses this magic as ints[0].
// 'NKL1' in the handle's little-endian int array.
constexpr int32_t kNikelGrallocMagic = 0x314c4b4e;

// Geometry of an imported client-target dmabuf.
//
// The composer receives an opaque gralloc native_handle_t.  The nikel
// allocator/mapper/composer contract (docs/ANDROID-GRAPHICS-PLAN-2026-12-02.md)
// is:
//
//   numFds = 1, data[0] = dma-buf fd
//   ints   = [magic='NKL1', version, width, height, PixelFormat,
//             stride_px, usage_lo, usage_hi, size, id, layer_count]
//
// If the magic does not match (for example a foreign gralloc handle) the
// buffer is assumed to be RGBA_8888 at the display size with
// stride == width * 4.  That fallback is enough for a first bring-up but can
// produce a skewed image if the allocator aligns the stride.
struct FbdevGuestBuffer {
    int fd = -1;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t strideBytes = 0;
    uint32_t stridePx = 0;
    uint32_t pixelFormat = 0;
    uint32_t sizeBytes = 0;
    bool geometryFromHandle = false;
};

bool FbdevParseGuestBuffer(buffer_handle_t handle, uint32_t fallbackWidth,
                           uint32_t fallbackHeight, FbdevGuestBuffer* out);

// A YCbCr 4:2:0 buffer described by the private nikel gralloc handle.  The
// stable composer blit path uses the same single-dmabuf layout as the
// allocator/mapper contract: all planes live in one fd and are addressed from
// the start of the mapping.
struct FbdevYuvBuffer {
    int fd = -1;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stridePx = 0;
    uint32_t pixelFormat = 0;
    uint32_t sizeBytes = 0;

    uint32_t yOffset = 0;
    uint32_t cbOffset = 0;
    uint32_t crOffset = 0;
    uint32_t chromaStride = 0;  // bytes per chroma row
    uint32_t chromaStep = 1;    // 1 = planar, 2 = interleaved
    bool crFirst = false;       // YV12/NV21
    uint32_t requiredBytes = 0;
};

// Parses a nikel YCbCr 4:2:0 handle (YCBCR_420_888 or YV12).  Returns false
// for foreign handles or formats the composer cannot convert.
bool FbdevParseGuestYuvBuffer(buffer_handle_t handle, FbdevYuvBuffer* out);

}  // namespace aidl::android::hardware::graphics::composer3::impl

#endif
