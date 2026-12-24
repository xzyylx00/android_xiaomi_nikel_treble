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

#include "YuvConverter.h"

#include <algorithm>
#include <cstring>

namespace aidl::android::hardware::graphics::composer3::impl {
namespace {

// Fixed-point (Q8) coefficients for the YCbCr -> RGB matrix.  The values come
// from the standard limited/full-range BT.601 and BT.709 definitions, e.g.
//
//   limited BT.601:
//     R = 1.164*(Y-16) + 1.596*(Cr-128)
//     G = 1.164*(Y-16) - 0.391*(Cb-128) - 0.813*(Cr-128)
//     B = 1.164*(Y-16) + 2.018*(Cb-128)
//
// scaled by 256.
struct Coefficients {
    int yScale;
    int yOffset;
    int rV;
    int gU;
    int gV;
    int bU;
};

Coefficients SelectCoefficients(bool bt709, bool fullRange) {
    if (bt709) {
        if (fullRange) {
            // 1.5748, 0.1873, 0.4681, 1.8556
            return {256, 0, 403, -48, -120, 475};
        }
        // 1.164, 1.793, 0.213, 0.533, 2.112
        return {298, 16, 459, -55, -136, 541};
    }
    if (fullRange) {
        // 1.402, 0.344, 0.714, 1.772
        return {256, 0, 359, -88, -183, 454};
    }
    // 1.164, 1.596, 0.391, 0.813, 2.018
    return {298, 16, 409, -100, -208, 516};
}

inline uint8_t Clamp(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return static_cast<uint8_t>(v);
}

// Packs one converted pixel as B,G,R,A in memory.
inline uint32_t YuvToBgra(uint8_t y, uint8_t cb, uint8_t cr, const Coefficients& c) {
    const int yy = c.yScale * (static_cast<int>(y) - c.yOffset);
    const int u = static_cast<int>(cb) - 128;
    const int v = static_cast<int>(cr) - 128;

    const int r = (yy + c.rV * v + 128) >> 8;
    const int g = (yy + c.gU * u + c.gV * v + 128) >> 8;
    const int b = (yy + c.bU * u + 128) >> 8;

    return static_cast<uint32_t>(Clamp(b)) | (static_cast<uint32_t>(Clamp(g)) << 8) |
           (static_cast<uint32_t>(Clamp(r)) << 16) | 0xFF000000u;
}

// Converts four horizontally adjacent pixels that share two chroma samples.
inline void Convert4(const uint8_t* y0, const uint8_t* y1, const uint8_t* cb, const uint8_t* cr,
                     int chromaStep, uint8_t* d0, uint8_t* d1, const Coefficients& c) {
    const uint8_t cb0 = cb[0];
    const uint8_t cr0 = cr[0];
    const uint8_t cb1 = cb[chromaStep];
    const uint8_t cr1 = cr[chromaStep];

    uint32_t p0[4];
    p0[0] = YuvToBgra(y0[0], cb0, cr0, c);
    p0[1] = YuvToBgra(y0[1], cb0, cr0, c);
    p0[2] = YuvToBgra(y0[2], cb1, cr1, c);
    p0[3] = YuvToBgra(y0[3], cb1, cr1, c);
    memcpy(d0, p0, sizeof(p0));

    uint32_t p1[4];
    p1[0] = YuvToBgra(y1[0], cb0, cr0, c);
    p1[1] = YuvToBgra(y1[1], cb0, cr0, c);
    p1[2] = YuvToBgra(y1[2], cb1, cr1, c);
    p1[3] = YuvToBgra(y1[3], cb1, cr1, c);
    memcpy(d1, p1, sizeof(p1));
}

// Fast path: identical source/destination size, no scaling.  Processes a 2x2
// Y block per iteration and emits 16 bytes per output row at a time so the
// write-combining framebuffer sees wide stores.
void ConvertSameSize(const YuvImage& src, int srcLeft, int srcTop, uint8_t* dst, int dstStride,
                     const Coefficients& c) {
    const int width = src.width;
    const int height = src.height;
    const int chromaX = srcLeft / 2;
    const int chromaY = srcTop / 2;

    for (int y = 0; y + 1 < height; y += 2) {
        const uint8_t* yRow0 = src.y + static_cast<size_t>(srcTop + y) * src.yStride + srcLeft;
        const uint8_t* yRow1 = yRow0 + src.yStride;
        const uint8_t* cbRow =
                src.cb + static_cast<size_t>(chromaY + y / 2) * src.chromaStride +
                static_cast<size_t>(chromaX) * src.chromaStep;
        const uint8_t* crRow =
                src.cr + static_cast<size_t>(chromaY + y / 2) * src.chromaStride +
                static_cast<size_t>(chromaX) * src.chromaStep;
        uint8_t* dRow0 = dst + static_cast<size_t>(y) * dstStride;
        uint8_t* dRow1 = dRow0 + dstStride;

        int x = 0;
        for (; x + 3 < width; x += 4) {
            Convert4(yRow0 + x, yRow1 + x,
                     cbRow + static_cast<size_t>(x / 2) * src.chromaStep,
                     crRow + static_cast<size_t>(x / 2) * src.chromaStep, src.chromaStep,
                     dRow0 + static_cast<size_t>(x) * 4, dRow1 + static_cast<size_t>(x) * 4, c);
        }
        // Tail pixels (0..3).  Chroma is shared for each pair of pixels.
        for (; x < width; ++x) {
            const int ci = x / 2;
            const uint8_t cb = cbRow[static_cast<size_t>(ci) * src.chromaStep];
            const uint8_t cr = crRow[static_cast<size_t>(ci) * src.chromaStep];
            const uint32_t p0 = YuvToBgra(yRow0[x], cb, cr, c);
            const uint32_t p1 = YuvToBgra(yRow1[x], cb, cr, c);
            memcpy(dRow0 + static_cast<size_t>(x) * 4, &p0, sizeof(p0));
            memcpy(dRow1 + static_cast<size_t>(x) * 4, &p1, sizeof(p1));
        }
    }

    if (height & 1) {
        const int y = height - 1;
        const uint8_t* yRow = src.y + static_cast<size_t>(srcTop + y) * src.yStride + srcLeft;
        const uint8_t* cbRow =
                src.cb + static_cast<size_t>(chromaY + y / 2) * src.chromaStride +
                static_cast<size_t>(chromaX) * src.chromaStep;
        const uint8_t* crRow =
                src.cr + static_cast<size_t>(chromaY + y / 2) * src.chromaStride +
                static_cast<size_t>(chromaX) * src.chromaStep;
        uint8_t* dRow = dst + static_cast<size_t>(y) * dstStride;
        for (int x = 0; x < width; ++x) {
            const int ci = x / 2;
            const uint8_t cb = cbRow[static_cast<size_t>(ci) * src.chromaStep];
            const uint8_t cr = crRow[static_cast<size_t>(ci) * src.chromaStep];
            const uint32_t p = YuvToBgra(yRow[x], cb, cr, c);
            memcpy(dRow + static_cast<size_t>(x) * 4, &p, sizeof(p));
        }
    }
}

void ConvertScaled(const YuvImage& src, int srcLeft, int srcTop, int srcWidth, int srcHeight,
                   uint8_t* dst, int dstStride, int dstWidth, int dstHeight,
                   const Coefficients& c) {
    const uint32_t stepX = (static_cast<uint32_t>(srcWidth) << 16) / static_cast<uint32_t>(dstWidth);
    const uint32_t stepY = (static_cast<uint32_t>(srcHeight) << 16) / static_cast<uint32_t>(dstHeight);

    uint32_t fixedY = static_cast<uint32_t>(srcTop) << 16;
    for (int dy = 0; dy < dstHeight; ++dy) {
        const int sy = static_cast<int>(fixedY >> 16);
        fixedY += stepY;

        const uint8_t* yRow = src.y + static_cast<size_t>(sy) * src.yStride;
        const uint8_t* cbRow = src.cb + static_cast<size_t>(sy / 2) * src.chromaStride;
        const uint8_t* crRow = src.cr + static_cast<size_t>(sy / 2) * src.chromaStride;
        uint8_t* dRow = dst + static_cast<size_t>(dy) * dstStride;

        uint32_t fixedX = static_cast<uint32_t>(srcLeft) << 16;
        for (int dx = 0; dx < dstWidth; ++dx) {
            const int sx = static_cast<int>(fixedX >> 16);
            fixedX += stepX;

            const size_t ci = static_cast<size_t>(sx / 2) * src.chromaStep;
            const uint32_t p = YuvToBgra(yRow[sx], cbRow[ci], crRow[ci], c);
            memcpy(dRow + static_cast<size_t>(dx) * 4, &p, sizeof(p));
        }
    }
}

}  // namespace

bool ConvertYuv420ToBgra(const YuvImage& src, int srcLeft, int srcTop, int srcWidth,
                         int srcHeight, uint8_t* dst, int dstStride, int dstWidth,
                         int dstHeight) {
    if (src.y == nullptr || src.cb == nullptr || src.cr == nullptr || dst == nullptr) {
        return false;
    }
    if (src.width <= 0 || src.height <= 0 || src.yStride <= 0 || src.chromaStride <= 0 ||
        (src.chromaStep != 1 && src.chromaStep != 2)) {
        return false;
    }
    if (srcLeft < 0 || srcTop < 0 || srcWidth <= 0 || srcHeight <= 0 ||
        srcLeft + srcWidth > src.width || srcTop + srcHeight > src.height) {
        return false;
    }
    if (dstStride < dstWidth * 4 || dstWidth <= 0 || dstHeight <= 0) {
        return false;
    }

    const Coefficients c = SelectCoefficients(src.bt709, src.fullRange);

    if (srcWidth == dstWidth && srcHeight == dstHeight && (srcLeft & 1) == 0 &&
        (srcTop & 1) == 0) {
        // Use a view cropped to the requested rectangle for the same-size fast
        // path.
        YuvImage view = src;
        view.width = srcWidth;
        view.height = srcHeight;
        view.y = src.y + static_cast<size_t>(srcTop) * src.yStride + srcLeft;
        view.cb = src.cb + static_cast<size_t>(srcTop / 2) * src.chromaStride +
                  static_cast<size_t>(srcLeft / 2) * src.chromaStep;
        view.cr = src.cr + static_cast<size_t>(srcTop / 2) * src.chromaStride +
                  static_cast<size_t>(srcLeft / 2) * src.chromaStep;
        ConvertSameSize(view, /*srcLeft=*/0, /*srcTop=*/0, dst, dstStride, c);
    } else {
        ConvertScaled(src, srcLeft, srcTop, srcWidth, srcHeight, dst, dstStride, dstWidth,
                      dstHeight, c);
    }

    return true;
}

}  // namespace aidl::android::hardware::graphics::composer3::impl
