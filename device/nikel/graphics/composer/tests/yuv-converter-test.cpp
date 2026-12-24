/*
 * Host-side unit test for the composer's YUV 4:2:0 -> BGRA converter.
 *
 * Build/run without any Android headers:
 *   g++ -std=c++17 -O2 -I.. yuv-converter-test.cpp ../src/YuvConverter.cpp -o yuv-converter-test
 *   ./yuv-converter-test
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "src/NikelYuvLayout.h"
#include "src/YuvConverter.h"

using aidl::android::hardware::graphics::composer3::impl::ConvertYuv420ToBgra;
using aidl::android::hardware::graphics::composer3::impl::kNikelFormatYcbcr420888;
using aidl::android::hardware::graphics::composer3::impl::kNikelFormatYv12;
using aidl::android::hardware::graphics::composer3::impl::kNikelGrallocMagicInt;
using aidl::android::hardware::graphics::composer3::impl::NikelYuvLayout;
using aidl::android::hardware::graphics::composer3::impl::ParseNikelYuvLayout;
using aidl::android::hardware::graphics::composer3::impl::YuvImage;

namespace {

int gFailures = 0;

void ExpectNear(const char* what, int got, int want, int tolerance = 4) {
    if (std::abs(got - want) > tolerance) {
        std::fprintf(stderr, "FAIL %s: got %d want %d (+/-%d)\n", what, got, want, tolerance);
        ++gFailures;
    }
}

struct Bgra {
    uint8_t b, g, r, a;
};

Bgra PixelAt(const std::vector<uint8_t>& buf, int stride, int x, int y) {
    Bgra p{};
    std::memcpy(&p, buf.data() + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4,
                sizeof(p));
    return p;
}

// Fills a planar 4:2:0 image where every 2x2 block has the same colour.
void FillSolid(YuvImage* img, uint8_t y, uint8_t cb, uint8_t cr) {
    for (int row = 0; row < img->height; ++row) {
        std::memset(const_cast<uint8_t*>(img->y) + static_cast<size_t>(row) * img->yStride, y,
                    img->width);
    }
    const int chromaHeight = (img->height + 1) / 2;
    const int chromaWidth = (img->width + 1) / 2;
    for (int row = 0; row < chromaHeight; ++row) {
        std::memset(const_cast<uint8_t*>(img->cb) + static_cast<size_t>(row) * img->chromaStride,
                    cb, chromaWidth);
        std::memset(const_cast<uint8_t*>(img->cr) + static_cast<size_t>(row) * img->chromaStride,
                    cr, chromaWidth);
    }
}

void TestKnownColors() {
    constexpr int kWidth = 8;
    constexpr int kHeight = 8;
    constexpr int kYStride = 32;
    constexpr int kCStride = 16;

    std::vector<uint8_t> yPlane(static_cast<size_t>(kYStride) * kHeight);
    std::vector<uint8_t> cbPlane(static_cast<size_t>(kCStride) * (kHeight / 2));
    std::vector<uint8_t> crPlane(static_cast<size_t>(kCStride) * (kHeight / 2));
    std::vector<uint8_t> dst(static_cast<size_t>(kWidth) * 4 * kHeight);

    YuvImage img;
    img.y = yPlane.data();
    img.cb = cbPlane.data();
    img.cr = crPlane.data();
    img.yStride = kYStride;
    img.chromaStride = kCStride;
    img.width = kWidth;
    img.height = kHeight;
    img.bt709 = false;
    img.fullRange = false;

    struct Case {
        const char* name;
        uint8_t y, cb, cr;
        int r, g, b;
    } cases[] = {
            {"black", 16, 128, 128, 0, 0, 0},
            {"white", 235, 128, 128, 255, 255, 255},
            {"red", 81, 90, 240, 255, 0, 0},
            {"green", 145, 54, 34, 0, 255, 0},
            {"blue", 41, 240, 110, 0, 0, 255},
            {"gray", 126, 128, 128, 128, 128, 128},
    };

    for (const auto& c : cases) {
        FillSolid(&img, c.y, c.cb, c.cr);
        std::fill(dst.begin(), dst.end(), 0xA5);
        if (!ConvertYuv420ToBgra(img, 0, 0, kWidth, kHeight, dst.data(), kWidth * 4, kWidth,
                                 kHeight)) {
            std::fprintf(stderr, "FAIL %s: conversion returned false\n", c.name);
            ++gFailures;
            continue;
        }
        for (int yy = 0; yy < kHeight; ++yy) {
            for (int xx = 0; xx < kWidth; ++xx) {
                const Bgra p = PixelAt(dst, kWidth * 4, xx, yy);
                ExpectNear(c.name, p.r, c.r);
                ExpectNear(c.name, p.g, c.g);
                ExpectNear(c.name, p.b, c.b);
                ExpectNear(c.name, p.a, 255, 0);
            }
        }
    }
}

void TestStrideAndCrop() {
    constexpr int kWidth = 6;
    constexpr int kHeight = 6;
    constexpr int kYStride = 16;
    constexpr int kCStride = 8;

    std::vector<uint8_t> yPlane(static_cast<size_t>(kYStride) * kHeight, 0xEE);
    std::vector<uint8_t> cbPlane(static_cast<size_t>(kCStride) * 3, 0xEE);
    std::vector<uint8_t> crPlane(static_cast<size_t>(kCStride) * 3, 0xEE);
    std::vector<uint8_t> dst(4 * 4 * 4, 0xA5);

    YuvImage img;
    img.y = yPlane.data();
    img.cb = cbPlane.data();
    img.cr = crPlane.data();
    img.yStride = kYStride;
    img.chromaStride = kCStride;
    img.width = kWidth;
    img.height = kHeight;
    FillSolid(&img, 235, 128, 128);  // white

    // Convert a 2x2 crop starting at (2,2) into a 4x4 destination (upscale).
    if (!ConvertYuv420ToBgra(img, 2, 2, 2, 2, dst.data(), 4 * 4, 4, 4)) {
        std::fprintf(stderr, "FAIL crop: conversion returned false\n");
        ++gFailures;
        return;
    }
    for (int yy = 0; yy < 4; ++yy) {
        for (int xx = 0; xx < 4; ++xx) {
            const Bgra p = PixelAt(dst, 4 * 4, xx, yy);
            ExpectNear("crop", p.r, 255);
            ExpectNear("crop", p.g, 255);
            ExpectNear("crop", p.b, 255);
        }
    }
}

void TestYv12PlaneSwap() {
    // A YV12 image has Y, V, U in memory.  The caller resolves the plane
    // offsets, so swapping the cb/cr pointers must still produce red.
    constexpr int kWidth = 4;
    constexpr int kHeight = 4;
    constexpr int kYStride = 8;
    constexpr int kCStride = 4;

    std::vector<uint8_t> yPlane(static_cast<size_t>(kYStride) * kHeight, 81);
    std::vector<uint8_t> vPlane(static_cast<size_t>(kCStride) * 2, 240);
    std::vector<uint8_t> uPlane(static_cast<size_t>(kCStride) * 2, 90);
    std::vector<uint8_t> dst(kWidth * 4 * kHeight);

    YuvImage img;
    img.y = yPlane.data();
    // I420 expects U then V.  YV12 stores V then U, so the composer passes
    // V as "cr" and U as "cb".
    img.cb = uPlane.data();
    img.cr = vPlane.data();
    img.yStride = kYStride;
    img.chromaStride = kCStride;
    img.width = kWidth;
    img.height = kHeight;
    img.crFirst = true;

    if (!ConvertYuv420ToBgra(img, 0, 0, kWidth, kHeight, dst.data(), kWidth * 4, kWidth,
                             kHeight)) {
        std::fprintf(stderr, "FAIL yv12: conversion returned false\n");
        ++gFailures;
        return;
    }
    const Bgra p = PixelAt(dst, kWidth * 4, 0, 0);
    ExpectNear("yv12.r", p.r, 255);
    ExpectNear("yv12.g", p.g, 0);
    ExpectNear("yv12.b", p.b, 0);
}

void TestInvalidParameters() {
    YuvImage img;
    uint8_t dst[16] = {};
    if (ConvertYuv420ToBgra(img, 0, 0, 1, 1, dst, 4, 1, 1)) {
        std::fprintf(stderr, "FAIL invalid: accepted empty image\n");
        ++gFailures;
    }
}

void TestNikelHandleLayouts() {
    // NKL1 handle ints: magic, version, width, height, format, stride,
    // usage_lo, usage_hi, size, id, layer_count.
    constexpr int32_t width = 384;
    constexpr int32_t height = 240;
    constexpr int32_t stride = 384;
    const uint32_t ySize = stride * height;
    const uint32_t chromaStride = stride / 2;
    const uint32_t chromaSize = chromaStride * (height / 2);
    const uint32_t required = ySize + 2 * chromaSize;

    int32_t ints[11] = {kNikelGrallocMagicInt,
                        1,
                        width,
                        height,
                        static_cast<int32_t>(kNikelFormatYcbcr420888),
                        stride,
                        0,
                        0,
                        static_cast<int32_t>(required),
                        1,
                        1};
    NikelYuvLayout layout;
    if (!ParseNikelYuvLayout(ints, 11, &layout)) {
        std::fprintf(stderr, "FAIL handle: YCBCR_420_888 rejected\n");
        ++gFailures;
        return;
    }
    ExpectNear("handle.width", static_cast<int>(layout.width), width, 0);
    ExpectNear("handle.height", static_cast<int>(layout.height), height, 0);
    ExpectNear("handle.chromaStride", static_cast<int>(layout.chromaStride),
               static_cast<int>(chromaStride), 0);
    if (layout.yOffset != 0 || layout.cbOffset != ySize ||
        layout.crOffset != ySize + chromaSize || layout.crFirst) {
        std::fprintf(stderr, "FAIL handle: bad YCBCR plane layout\n");
        ++gFailures;
    }

    ints[4] = static_cast<int32_t>(kNikelFormatYv12);
    if (!ParseNikelYuvLayout(ints, 11, &layout)) {
        std::fprintf(stderr, "FAIL handle: YV12 rejected\n");
        ++gFailures;
    } else if (layout.yOffset != 0 || layout.crOffset != ySize ||
               layout.cbOffset != ySize + chromaSize || !layout.crFirst) {
        std::fprintf(stderr, "FAIL handle: bad YV12 plane layout\n");
        ++gFailures;
    }

    // Odd luma stride cannot address half-stride chroma rows.
    ints[4] = static_cast<int32_t>(kNikelFormatYcbcr420888);
    ints[5] = stride + 1;
    if (ParseNikelYuvLayout(ints, 11, &layout)) {
        std::fprintf(stderr, "FAIL handle: accepted odd stride\n");
        ++gFailures;
    }

    // Allocation smaller than the three planes.
    ints[5] = stride;
    ints[8] = static_cast<int32_t>(required - 1);
    if (ParseNikelYuvLayout(ints, 11, &layout)) {
        std::fprintf(stderr, "FAIL handle: accepted short allocation\n");
        ++gFailures;
    }

    // Unsupported format (RGBA) must stay on the client path.
    ints[8] = static_cast<int32_t>(required);
    ints[4] = 1;
    if (ParseNikelYuvLayout(ints, 11, &layout)) {
        std::fprintf(stderr, "FAIL handle: accepted RGBA as YUV\n");
        ++gFailures;
    }

    // 4:2:0 dimensions must be even.
    ints[4] = static_cast<int32_t>(kNikelFormatYcbcr420888);
    ints[2] = width - 1;
    ints[5] = stride;
    if (ParseNikelYuvLayout(ints, 11, &layout)) {
        std::fprintf(stderr, "FAIL handle: accepted odd width\n");
        ++gFailures;
    }
}

}  // namespace

int main() {
    TestKnownColors();
    TestStrideAndCrop();
    TestYv12PlaneSwap();
    TestInvalidParameters();
    TestNikelHandleLayouts();

    if (gFailures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", gFailures);
        return EXIT_FAILURE;
    }
    std::printf("yuv-converter-test: all tests passed\n");
    return EXIT_SUCCESS;
}
