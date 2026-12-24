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

#ifndef ANDROID_HWC_YUVCONVERTER_H
#define ANDROID_HWC_YUVCONVERTER_H

#include <cstdint>

namespace aidl::android::hardware::graphics::composer3::impl {

// A YCbCr 4:2:0 image.  Plane pointers point at the first sample that belongs
// to the image; the strides are in bytes.  `chromaStep` is 1 for planar data
// and 2 for semi-planar (NV12/NV21) data.  When `chromaStep` is 2, `cb` points
// at the Cb byte and `cr` at the Cr byte in the interleaved plane (for NV21
// `crFirst` is true and the two pointers are swapped).
struct YuvImage {
    const uint8_t* y = nullptr;
    const uint8_t* cb = nullptr;
    const uint8_t* cr = nullptr;
    int yStride = 0;
    int chromaStride = 0;
    int chromaStep = 1;
    int width = 0;
    int height = 0;
    bool crFirst = false;
    bool bt709 = false;
    bool fullRange = false;
};

// Converts the given rectangle of a 4:2:0 image to BGRA bytes in `dst` (the
// byte order of /dev/fb0 on this device: B, G, R, A).  `srcLeft`/`srcTop` must
// be non-negative and the rectangle must lie inside the image.  The
// destination rectangle is `dstWidth` x `dstHeight`; nearest-neighbour
// sampling is used when it differs from the source rectangle.
//
// Returns false for invalid parameters.  This function has no Android
// dependencies, so it can be exercised by a host-side unit test.
bool ConvertYuv420ToBgra(const YuvImage& src, int srcLeft, int srcTop, int srcWidth,
                         int srcHeight, uint8_t* dst, int dstStride, int dstWidth,
                         int dstHeight);

}  // namespace aidl::android::hardware::graphics::composer3::impl

#endif  // ANDROID_HWC_YUVCONVERTER_H
