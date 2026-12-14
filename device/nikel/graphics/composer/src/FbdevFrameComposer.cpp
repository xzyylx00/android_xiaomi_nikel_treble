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

#include "FbdevFrameComposer.h"

#include <sys/mman.h>
#include <unistd.h>

#include <linux/dma-buf.h>
#include <sys/ioctl.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#endif

#include <sync/sync.h>

#include <android-base/properties.h>

#include "Display.h"
#include "Layer.h"
#include "Time.h"
#include "YuvConverter.h"

namespace aidl::android::hardware::graphics::composer3::impl {

namespace {

constexpr int32_t kDataspaceStandardMask = 63 << 16;
constexpr int32_t kDataspaceStandardBt709 = 1 << 16;
constexpr int32_t kDataspaceRangeMask = 7 << 27;
constexpr int32_t kDataspaceRangeFull = 1 << 27;

inline uint32_t SwapRedBlue(uint32_t v) {
    return (v & 0xFF00FF00u) | ((v & 0x00FF0000u) >> 16) | ((v & 0x000000FFu) << 16);
}

// Wait for an acquire fence.  This matches the poll()-based sync_wait shim used
// by the composer: > 0 means ready, 0 means timeout, < 0 means error.
HWC3::Error WaitForFence(FencedBuffer& buffer, const char* what) {
    ::android::base::unique_fd fence = buffer.getFence();
    if (!fence.ok()) {
        return HWC3::Error::None;
    }

    int err;
    do {
        // 1 second is generous; a hung producer should not wedge the HAL.
        err = sync_wait(fence.get(), 1000);
    } while (err < 0 && errno == EINTR);

    if (err < 0) {
        ALOGE("%s: sync_wait on %s failed: %s", __FUNCTION__, what, strerror(errno));
        return HWC3::Error::NoResources;
    }
    if (err == 0) {
        ALOGE("%s: timeout waiting for %s acquire fence", __FUNCTION__, what);
        return HWC3::Error::NoResources;
    }
    return HWC3::Error::None;
}

// Chooses the YCbCr matrix from the layer dataspace.  UNKNOWN follows the
// Android defaults (BT.601 below 720p, BT.709 at/above 720p) and limited range.
void SelectYuvColorSpace(common::Dataspace dataspace, uint32_t width, uint32_t height,
                         bool* outBt709, bool* outFullRange) {
    const int32_t ds = static_cast<int32_t>(dataspace);
    const int32_t standard = ds & kDataspaceStandardMask;
    const int32_t range = ds & kDataspaceRangeMask;

    bool bt709 = (standard == kDataspaceStandardBt709);
    if (standard == 0) {  // STANDARD_UNSPECIFIED / UNKNOWN
        bt709 = width >= 1280 || height >= 720;
    }
    *outBt709 = bt709;
    *outFullRange = (range == kDataspaceRangeFull);
}


// Copy one row of RGBA_8888 (SurfaceFlinger's client target) into the BGRA
// framebuffer, swapping the R and B bytes.
//
// fb0 is mmap()ed by simplefb through fb_pgprotect(), i.e. write-combining.
// A vectorised 32-bit mask/shift swap (which is what clang emits for the old
// scalar loop) only reaches ~1.4 GB/s into WC memory; a single-byte-shuffle
// with NEON TBL reaches the same ~2.1 GB/s as a plain 16-byte copy, so the
// R/B swap becomes effectively free.  Measured on v10, 1080x1920:
//   scalar / mask-swap 6.2 ms, TBL swap 3.8 ms, plain NEON copy 3.9 ms.
inline void SwapRedBlueRow(const uint8_t* src, uint8_t* dst, uint32_t widthPx) {
#if defined(__ARM_NEON) || defined(__aarch64__)
    // Per 4-byte pixel: [R,G,B,A] -> [B,G,R,A].
    static const uint8_t kSwapRB[16] = {2, 1, 0, 3, 6, 5, 4, 7,
                                        10, 9, 8, 11, 14, 13, 12, 15};
    const uint8x16_t idx = vld1q_u8(kSwapRB);
    const uint32_t n = widthPx * 4;
    uint32_t x = 0;
    for (; x + 16 <= n; x += 16) {
        vst1q_u8(dst + x, vqtbl1q_u8(vld1q_u8(src + x), idx));
    }
    for (; x + 4 <= n; x += 4) {
        uint32_t v;
        memcpy(&v, src + x, sizeof(v));
        v = SwapRedBlue(v);
        memcpy(dst + x, &v, sizeof(v));
    }
#else
    for (uint32_t x = 0; x < widthPx; ++x) {
        uint32_t v;
        memcpy(&v, src + static_cast<size_t>(x) * 4, sizeof(v));
        v = SwapRedBlue(v);
        memcpy(dst + static_cast<size_t>(x) * 4, &v, sizeof(v));
    }
#endif
}

}  // namespace

FbdevFrameComposer::~FbdevFrameComposer() {
    std::lock_guard<std::mutex> lock(mMutex);
    FbdevClose(&mFbdev);
}

HWC3::Error FbdevFrameComposer::init() {
    std::lock_guard<std::mutex> lock(mMutex);
    ALOGI("%s: opening /dev/fb0 for client-composition presentation", __FUNCTION__);
    return FbdevOpen(&mFbdev, /*map=*/true);
}

HWC3::Error FbdevFrameComposer::registerOnHotplugCallback(const HotplugCallback& cb) {
    std::lock_guard<std::mutex> lock(mMutex);
    mHotplugCallback = cb;
    return HWC3::Error::None;
}

HWC3::Error FbdevFrameComposer::unregisterOnHotplugCallback() {
    std::lock_guard<std::mutex> lock(mMutex);
    mHotplugCallback = nullptr;
    return HWC3::Error::None;
}

HWC3::Error FbdevFrameComposer::onDisplayCreate(Display* display) {
    ALOGI("%s: display:%" PRId64, __FUNCTION__, display->getId());
    return HWC3::Error::None;
}

HWC3::Error FbdevFrameComposer::onDisplayDestroy(Display* display) {
    ALOGI("%s: display:%" PRId64, __FUNCTION__, display->getId());
    return HWC3::Error::None;
}

HWC3::Error FbdevFrameComposer::onDisplayClientTargetSet(Display* display) {
    DEBUG_LOG("%s: display:%" PRId64, __FUNCTION__, display->getId());
    // The target is mapped and copied synchronously in presentDisplay(), so
    // there is nothing to pin here.
    return HWC3::Error::None;
}

HWC3::Error FbdevFrameComposer::validateDisplay(Display* display, DisplayChanges* outChanges) {
    const std::vector<Layer*>& layers = display->getOrderedLayers();
    size_t forced = 0;
    size_t device = 0;
    // Escape hatch for device bring-up: set debug.nikel.hwc.video_device=0 to
    // restore the old all-CLIENT behaviour without replacing the binary.
    const bool allowVideoDevice =
            ::android::base::GetProperty("debug.nikel.hwc.video_device", "1") != "0";

    for (Layer* layer : layers) {
        const auto composition = layer->getCompositionType();

        // SurfaceFlinger must not be asked to change a CLIENT layer.  It
        // requests DEVICE for normal buffers; keep that request only for the
        // YCbCr 4:2:0 video layers this composer can convert itself.
        if (composition == Composition::CLIENT) {
            FbdevYuvBuffer yuv = {};
            if (FbdevParseGuestYuvBuffer(layer->getBuffer().getBuffer(), &yuv)) {
                // Cannot promote CLIENT -> DEVICE.  SurfaceFlinger (or the
                // app) chose GPU composition for a YUV layer; rate-limit the
                // diagnostic so a black video does not flood the log.
                static uint64_t sClientYuvWarnings = 0;
                if ((sClientYuvWarnings++ % 300) == 0) {
                    ALOGW("%s: display:%" PRId64 " layer:%" PRId64
                          " is YUV (format:0x%x %ux%u) but SF requested CLIENT; cannot promote",
                          __FUNCTION__, display->getId(), layer->getId(), yuv.pixelFormat,
                          yuv.width, yuv.height);
                }
            }
            continue;
        }

        if (composition == Composition::DEVICE && allowVideoDevice &&
            canPresentLayerAsDevice(layer)) {
            ++device;
            DEBUG_LOG("%s: display:%" PRId64 " keeping layer:%" PRId64 " DEVICE (YUV)", __FUNCTION__,
                      display->getId(), layer->getId());
            continue;
        }

        outChanges->addLayerCompositionChange(display->getId(), layer->getId(),
                                              Composition::CLIENT);
        ++forced;
    }

    if (forced > 0 || device > 0) {
        DEBUG_LOG("%s: display:%" PRId64 " forced %zu layer(s) to CLIENT, kept %zu DEVICE",
                  __FUNCTION__, display->getId(), forced, device);
    }
    return HWC3::Error::None;
}

bool FbdevFrameComposer::canPresentLayerAsDevice(Layer* layer) const {
    if (layer == nullptr) {
        return false;
    }

    // The CPU converter only handles opaque, untransformed 4:2:0 content.
    // Anything that needs blending/rotation stays on the client path.
    if (layer->getPlaneAlpha() < 0.999f) {
        return false;
    }
    const auto blendMode = layer->getBlendMode();
    if (blendMode != common::BlendMode::NONE && blendMode != common::BlendMode::PREMULTIPLIED) {
        return false;
    }
    if (static_cast<int32_t>(layer->getTransform()) != 0) {
        return false;
    }

    const common::Rect frame = layer->getDisplayFrame();
    if (frame.right <= frame.left || frame.bottom <= frame.top) {
        return false;
    }
    const common::FRect crop = layer->getSourceCrop();
    if (crop.right <= crop.left || crop.bottom <= crop.top) {
        return false;
    }
    if (layer->getNumVisibleRegions() == 0) {
        // Hidden/fully occluded: keep it on the client path so the composer
        // does not paint a stale video frame over the UI.
        return false;
    }

    FbdevYuvBuffer yuv = {};
    return FbdevParseGuestYuvBuffer(layer->getBuffer().getBuffer(), &yuv);
}

HWC3::Error FbdevFrameComposer::presentDisplay(
    Display* display, ::android::base::unique_fd* outDisplayFence,
    std::unordered_map<int64_t, ::android::base::unique_fd>* outLayerFences) {
    // No present fence: the service advertises
    // Capability::PRESENT_FENCE_IS_NOT_RELIABLE.  Buffers are ready for reuse
    // as soon as this call returns because the copy below is synchronous.
    outDisplayFence->reset();
    outLayerFences->clear();

    std::lock_guard<std::mutex> lock(mMutex);

    HWC3::Error error = presentClientTargetLocked(display);
    if (error != HWC3::Error::None) {
        return error;
    }

    return presentVideoLayersLocked(display);
}

HWC3::Error FbdevFrameComposer::presentClientTargetLocked(Display* display) {
    if (mFbdev.map == nullptr) {
        ALOGE("%s: /dev/fb0 is not mapped", __FUNCTION__);
        return HWC3::Error::NoResources;
    }
    if (mFbdev.bpp != 32) {
        ALOGE("%s: unsupported fb0 bpp:%u (need 32)", __FUNCTION__, mFbdev.bpp);
        return HWC3::Error::Unsupported;
    }

    FencedBuffer& clientTarget = display->getClientTarget();

    HWC3::Error fenceError = WaitForFence(clientTarget, "client target");
    if (fenceError != HWC3::Error::None) {
        return fenceError;
    }

    buffer_handle_t handle = clientTarget.getBuffer();
    if (handle == nullptr) {
        // Nothing has been composed yet (e.g. power-on); not an error.
        return HWC3::Error::None;
    }

    FbdevGuestBuffer guest;
    if (!FbdevParseGuestBuffer(handle, mFbdev.width, mFbdev.height, &guest)) {
        return HWC3::Error::BadParameter;
    }
    if (guest.fd <= 0) {
        ALOGE("%s: invalid client target dma-buf fd %d", __FUNCTION__, guest.fd);
        return HWC3::Error::BadParameter;
    }

    // RGBA_8888 and RGBX_8888 are the only 4-byte formats the fb0 blit
    // supports.  Anything else would silently produce wrong colours.
    if (guest.pixelFormat != 1 /*RGBA_8888*/ && guest.pixelFormat != 2 /*RGBX_8888*/ &&
        guest.geometryFromHandle) {
        ALOGE("%s: unsupported client target PixelFormat %u", __FUNCTION__, guest.pixelFormat);
        return HWC3::Error::Unsupported;
    }

    const size_t frameBytes = static_cast<size_t>(guest.strideBytes) * guest.height;
    const size_t mapLength = std::max<size_t>(frameBytes, guest.sizeBytes);
    void* src = mmap(nullptr, mapLength, PROT_READ, MAP_SHARED, guest.fd, 0);
    if (src == MAP_FAILED) {
        ALOGE("%s: mmap client target fd=%d (%zu bytes) failed: %s", __FUNCTION__, guest.fd,
              mapLength, strerror(errno));
        return HWC3::Error::NoResources;
    }

    // Invalidate the CPU cache for the dma-buf before reading.  Some heaps do
    // not implement the ioctl; ignore ENOTTY/EINVAL in that case.
    struct dma_buf_sync sync = {};
    sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ;
    (void)ioctl(guest.fd, DMA_BUF_IOCTL_SYNC, &sync);

    const uint32_t copyWidth = std::min(guest.width, mFbdev.width);
    const uint32_t copyHeight = std::min(guest.height, mFbdev.height);
    const size_t srcStridePx = guest.strideBytes / 4;
    const size_t dstStridePx = mFbdev.stride / 4;

    if (mFrameCount == 0) {
        ALOGI("%s: first blit dst=%p smem_start=0x%lx fb_stride=%zu src_stride=%zu",
              __FUNCTION__, mFbdev.map, mFbdev.smemStart, dstStridePx * 4,
              srcStridePx * 4);
    }

    const auto* srcBytes = static_cast<const uint8_t*>(src);
    auto* dstBytes = static_cast<uint8_t*>(mFbdev.map);
    const size_t srcStrideBytes = guest.strideBytes;
    const size_t dstStrideBytes = mFbdev.stride;
    for (uint32_t y = 0; y < copyHeight; ++y) {
        SwapRedBlueRow(srcBytes + static_cast<size_t>(y) * srcStrideBytes,
                       dstBytes + static_cast<size_t>(y) * dstStrideBytes, copyWidth);
    }

    munmap(src, mapLength);

    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
    (void)ioctl(guest.fd, DMA_BUF_IOCTL_SYNC, &sync);

    if (++mFrameCount == 1 || (mFrameCount % 300) == 0) {
        ALOGI("%s: presented frame %" PRIu64 " (%ux%u from %ux%u, stride %u/%u)", __FUNCTION__,
              mFrameCount, copyWidth, copyHeight, guest.width, guest.height, guest.strideBytes,
              mFbdev.stride);
    }

    return HWC3::Error::None;
}

HWC3::Error FbdevFrameComposer::presentVideoLayersLocked(Display* display) {
    if (mFbdev.map == nullptr || mFbdev.bpp != 32) {
        return HWC3::Error::None;
    }

    // The client target was already blitted (it represents all CLIENT layers
    // and the background).  Device layers are drawn in ascending z-order on
    // top of it, which is exactly the composition order for a full-screen
    // video overlay.
    for (Layer* layer : display->getOrderedLayers()) {
        if (layer->getCompositionType() != Composition::DEVICE) {
            continue;
        }

        FbdevYuvBuffer yuv = {};
        buffer_handle_t handle = layer->getBuffer().getBuffer();
        if (!FbdevParseGuestYuvBuffer(handle, &yuv)) {
            ALOGE("%s: DEVICE layer:%" PRId64 " is not a supported YUV buffer", __FUNCTION__,
                  layer->getId());
            continue;
        }

        HWC3::Error fenceError = WaitForFence(layer->getBuffer(), "video layer");
        if (fenceError != HWC3::Error::None) {
            continue;
        }

        const size_t mapLength = std::max<size_t>(yuv.requiredBytes, yuv.sizeBytes);
        void* base = mmap(nullptr, mapLength, PROT_READ, MAP_SHARED, yuv.fd, 0);
        if (base == MAP_FAILED) {
            ALOGE("%s: mmap video layer:%" PRId64 " fd=%d (%zu bytes) failed: %s", __FUNCTION__,
                  layer->getId(), yuv.fd, mapLength, strerror(errno));
            continue;
        }

        struct dma_buf_sync sync = {};
        sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ;
        (void)ioctl(yuv.fd, DMA_BUF_IOCTL_SYNC, &sync);

        // Source crop.  FRect uses pixels; clamp to the buffer and keep at
        // least one pixel.
        common::FRect crop = layer->getSourceCrop();
        int cropLeft = static_cast<int>(std::floor(crop.left));
        int cropTop = static_cast<int>(std::floor(crop.top));
        int cropRight = static_cast<int>(std::ceil(crop.right));
        int cropBottom = static_cast<int>(std::ceil(crop.bottom));
        if (cropRight <= cropLeft || cropBottom <= cropTop) {
            cropLeft = 0;
            cropTop = 0;
            cropRight = static_cast<int>(yuv.width);
            cropBottom = static_cast<int>(yuv.height);
        }
        cropLeft = std::max(0, std::min(cropLeft, static_cast<int>(yuv.width) - 1));
        cropTop = std::max(0, std::min(cropTop, static_cast<int>(yuv.height) - 1));
        cropRight = std::max(cropLeft + 1, std::min(cropRight, static_cast<int>(yuv.width)));
        cropBottom = std::max(cropTop + 1, std::min(cropBottom, static_cast<int>(yuv.height)));

        // Destination rectangle.  The client target already contains the
        // background/UI; only the layer's display frame is overwritten.
        common::Rect frame = layer->getDisplayFrame();
        const int frameLeft = std::max(0, std::min(frame.left, static_cast<int32_t>(mFbdev.width)));
        const int frameTop = std::max(0, std::min(frame.top, static_cast<int32_t>(mFbdev.height)));
        const int frameRight =
                std::max(frameLeft, std::min(frame.right, static_cast<int32_t>(mFbdev.width)));
        const int frameBottom =
                std::max(frameTop, std::min(frame.bottom, static_cast<int32_t>(mFbdev.height)));
        if (frameRight <= frameLeft || frameBottom <= frameTop) {
            sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
            (void)ioctl(yuv.fd, DMA_BUF_IOCTL_SYNC, &sync);
            munmap(base, mapLength);
            continue;
        }

        YuvImage image;
        image.y = static_cast<const uint8_t*>(base) + yuv.yOffset;
        image.cb = static_cast<const uint8_t*>(base) + yuv.cbOffset;
        image.cr = static_cast<const uint8_t*>(base) + yuv.crOffset;
        image.yStride = static_cast<int>(yuv.stridePx);
        image.chromaStride = static_cast<int>(yuv.chromaStride);
        image.chromaStep = static_cast<int>(yuv.chromaStep);
        image.width = static_cast<int>(yuv.width);
        image.height = static_cast<int>(yuv.height);
        image.crFirst = yuv.crFirst;
        SelectYuvColorSpace(layer->getDataspace(), yuv.width, yuv.height, &image.bt709,
                            &image.fullRange);

        uint8_t* dst = static_cast<uint8_t*>(mFbdev.map) +
                       static_cast<size_t>(frameTop) * mFbdev.stride +
                       static_cast<size_t>(frameLeft) * 4;
        const bool converted = ConvertYuv420ToBgra(
                image, cropLeft, cropTop, cropRight - cropLeft, cropBottom - cropTop, dst,
                static_cast<int>(mFbdev.stride), frameRight - frameLeft, frameBottom - frameTop);

        sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
        (void)ioctl(yuv.fd, DMA_BUF_IOCTL_SYNC, &sync);
        munmap(base, mapLength);

        if (converted) {
            if (++mVideoFrameCount == 1 || (mVideoFrameCount % 300) == 0) {
                ALOGI("%s: presented video frame %" PRIu64
                      " layer:%" PRId64 " format:0x%x %ux%u -> [%d,%d,%d,%d] (%s%s)",
                      __FUNCTION__, mVideoFrameCount, layer->getId(), yuv.pixelFormat, yuv.width,
                      yuv.height, frameLeft, frameTop, frameRight, frameBottom,
                      image.bt709 ? "BT709" : "BT601", image.fullRange ? " full" : " limited");
            }
        } else {
            ALOGE("%s: YUV conversion failed for layer:%" PRId64, __FUNCTION__, layer->getId());
        }
    }

    return HWC3::Error::None;
}

HWC3::Error FbdevFrameComposer::onActiveConfigChange(Display* display) {
    ALOGI("%s: display:%" PRId64, __FUNCTION__, display->getId());
    return HWC3::Error::None;
}

}  // namespace aidl::android::hardware::graphics::composer3::impl
