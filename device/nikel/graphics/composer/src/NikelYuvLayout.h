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

#ifndef ANDROID_HWC_NIKELYUVLAYOUT_H
#define ANDROID_HWC_NIKELYUVLAYOUT_H

#include <cstdint>

namespace aidl::android::hardware::graphics::composer3::impl {

// 'NKL1' from the nikel gralloc handle contract.
constexpr int32_t kNikelGrallocMagicInt = 0x314c4b4e;

// PixelFormat values the composer knows how to convert.  These match
// android.hardware.graphics.common.PixelFormat.
constexpr uint32_t kNikelFormatYcbcr420888 = 35;
constexpr uint32_t kNikelFormatYv12 = 0x32315659;

// Plane layout for a nikel YCbCr 4:2:0 handle.  All planes live in the single
// dmabuf that the handle carries, so offsets are from the start of the mapping.
struct NikelYuvLayout {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stridePx = 0;
    uint32_t pixelFormat = 0;
    uint32_t sizeBytes = 0;

    uint32_t yOffset = 0;
    uint32_t cbOffset = 0;
    uint32_t crOffset = 0;
    uint32_t chromaStride = 0;
    uint32_t chromaStep = 1;
    bool crFirst = false;
    uint32_t requiredBytes = 0;
};

// Parses the integer array of a nikel gralloc handle (i.e. handle->data +
// handle->numFds).  This is deliberately independent of Android headers so
// the exact same logic can be exercised by a host-side test.
inline bool ParseNikelYuvLayout(const int32_t* ints, int numInts, NikelYuvLayout* out) {
    if (ints == nullptr || out == nullptr || numInts < 6) {
        return false;
    }

    if (ints[0] != kNikelGrallocMagicInt || ints[2] <= 0 || ints[3] <= 0 || ints[5] <= 0 ||
        ints[5] < ints[2]) {
        return false;
    }

    const uint32_t width = static_cast<uint32_t>(ints[2]);
    const uint32_t height = static_cast<uint32_t>(ints[3]);
    const uint32_t format = static_cast<uint32_t>(ints[4]);
    const uint32_t stride = static_cast<uint32_t>(ints[5]);

    if (format != kNikelFormatYcbcr420888 && format != kNikelFormatYv12) {
        return false;
    }
    // 4:2:0 requires even dimensions; the mapper's PLANE_LAYOUTS use
    // width/2 and height/2.
    if ((width & 1) != 0 || (height & 1) != 0) {
        return false;
    }
    if ((stride & 1) != 0) {
        return false;
    }

    const uint32_t chromaHeight = (height + 1) / 2;
    const uint32_t ySize = stride * height;
    const uint32_t chromaStride = stride / 2;
    const uint32_t chromaSize = chromaStride * chromaHeight;
    const uint32_t required = ySize + chromaSize * 2;

    *out = NikelYuvLayout{};
    out->width = width;
    out->height = height;
    out->stridePx = stride;
    out->pixelFormat = format;
    out->sizeBytes = (numInts >= 9) ? static_cast<uint32_t>(ints[8]) : 0;
    out->chromaStride = chromaStride;
    out->chromaStep = 1;
    out->requiredBytes = required;

    if (format == kNikelFormatYv12) {
        // YV12 stores Y, V (Cr), U (Cb).
        out->yOffset = 0;
        out->crOffset = ySize;
        out->cbOffset = ySize + chromaSize;
        out->crFirst = true;
    } else {
        // nikel's YCBCR_420_888 is planar Y, Cb, Cr.
        out->yOffset = 0;
        out->cbOffset = ySize;
        out->crOffset = ySize + chromaSize;
        out->crFirst = false;
    }

    if (out->sizeBytes != 0 && out->sizeBytes < required) {
        return false;
    }
    return true;
}

}  // namespace aidl::android::hardware::graphics::composer3::impl

#endif  // ANDROID_HWC_NIKELYUVLAYOUT_H
