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

#include "Fbdev.h"

#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "NikelYuvLayout.h"

namespace aidl::android::hardware::graphics::composer3::impl {

namespace {
// PixelFormat.RGBA_8888 from android.hardware.graphics.common.
constexpr uint32_t kPixelFormatRgba8888 = 1;
}  // namespace

HWC3::Error FbdevOpen(FbdevInfo* info, bool map) {
    if (info == nullptr) return HWC3::Error::BadParameter;
    *info = FbdevInfo{};

    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("%s: open /dev/fb0 failed: %s", __FUNCTION__, strerror(errno));
        return HWC3::Error::NoResources;
    }

    struct fb_var_screeninfo var = {};
    struct fb_fix_screeninfo fix = {};
    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) != 0) {
        ALOGE("%s: FBIOGET_VSCREENINFO failed: %s", __FUNCTION__, strerror(errno));
        close(fd);
        return HWC3::Error::NoResources;
    }
    if (ioctl(fd, FBIOGET_FSCREENINFO, &fix) != 0) {
        ALOGE("%s: FBIOGET_FSCREENINFO failed: %s", __FUNCTION__, strerror(errno));
        close(fd);
        return HWC3::Error::NoResources;
    }

    info->fd = fd;
    info->width = var.xres;
    info->height = var.yres;
    info->stride = fix.line_length;
    info->bpp = var.bits_per_pixel;
    info->smemStart = fix.smem_start;
    info->smemLen = fix.smem_len;
    info->xoffset = var.xoffset;
    info->yoffset = var.yoffset;

    // The panel reports its physical size in millimetres.  Fall back to
    // sensible phone values if the simplefb driver leaves them at zero.
    if (var.width > 0) {
        info->dpiX = static_cast<uint32_t>((static_cast<uint64_t>(var.xres) * 254 + 5) /
                                           (static_cast<uint64_t>(var.width) * 10));
    }
    if (var.height > 0) {
        info->dpiY = static_cast<uint32_t>((static_cast<uint64_t>(var.yres) * 254 + 5) /
                                           (static_cast<uint64_t>(var.height) * 10));
    }
    if (info->dpiX == 0) info->dpiX = 420;
    if (info->dpiY == 0) info->dpiY = 420;

    ALOGI("%s: %ux%u stride=%u bpp=%u smem_start=0x%lx smem_len=%u xoff=%u yoff=%u "
          "(%ux%u mm, dpi %ux%u)",
          __FUNCTION__, info->width, info->height, info->stride, info->bpp,
          info->smemStart, info->smemLen, info->xoffset, info->yoffset, var.width,
          var.height, info->dpiX, info->dpiY);

    if (map) {
        info->mapSize = fix.smem_len;
        const size_t frameBytes = static_cast<size_t>(info->stride) * info->height;
        if (info->mapSize < frameBytes) {
            ALOGW("%s: smem_len (%zu) < stride*height (%zu); using frame size", __FUNCTION__,
                  info->mapSize, frameBytes);
            info->mapSize = frameBytes;
        }
        void* ptr = mmap(nullptr, info->mapSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (ptr == MAP_FAILED) {
            ALOGE("%s: mmap fb0 (%zu bytes) failed: %s", __FUNCTION__, info->mapSize,
                  strerror(errno));
            close(fd);
            info->fd = -1;
            return HWC3::Error::NoResources;
        }
        info->map = static_cast<uint8_t*>(ptr);
    }

    return HWC3::Error::None;
}

void FbdevClose(FbdevInfo* info) {
    if (info == nullptr) return;
    if (info->map != nullptr) {
        munmap(info->map, info->mapSize);
        info->map = nullptr;
    }
    if (info->fd >= 0) {
        close(info->fd);
        info->fd = -1;
    }
}

bool FbdevParseGuestBuffer(buffer_handle_t handle, uint32_t fallbackWidth,
                           uint32_t fallbackHeight, FbdevGuestBuffer* out) {
    if (handle == nullptr || out == nullptr) return false;
    if (handle->version != sizeof(native_handle_t) || handle->numFds < 1) {
        ALOGE("%s: invalid native handle (version=%d numFds=%d)", __FUNCTION__,
              handle->version, handle->numFds);
        return false;
    }

    *out = FbdevGuestBuffer{};
    out->fd = handle->data[0];

    const int* ints = handle->data + handle->numFds;
    if (handle->numInts >= 6 && ints[0] == kNikelGrallocMagic && ints[2] > 0 && ints[3] > 0 &&
        ints[5] > 0 && ints[5] >= ints[2]) {
        // magic, version, width, height, PixelFormat, stride_px, ...
        out->width = static_cast<uint32_t>(ints[2]);
        out->height = static_cast<uint32_t>(ints[3]);
        out->pixelFormat = static_cast<uint32_t>(ints[4]);
        out->stridePx = static_cast<uint32_t>(ints[5]);
        out->strideBytes = static_cast<uint32_t>(ints[5]) * 4;
        out->geometryFromHandle = true;
        if (handle->numInts >= 9) {
            out->sizeBytes = static_cast<uint32_t>(ints[8]);
        }
    } else {
        out->width = fallbackWidth;
        out->height = fallbackHeight;
        out->strideBytes = fallbackWidth * 4;
        out->stridePx = fallbackWidth;
        out->pixelFormat = kPixelFormatRgba8888;
        out->geometryFromHandle = false;
    }

    return out->width > 0 && out->height > 0 && out->strideBytes > 0;
}

bool FbdevParseGuestYuvBuffer(buffer_handle_t handle, FbdevYuvBuffer* out) {
    if (handle == nullptr || out == nullptr) return false;
    if (handle->version != sizeof(native_handle_t) || handle->numFds != 1 ||
        handle->numInts < 6) {
        return false;
    }

    // Equivalent to GraphicBufferMapper::lockYCbCr() for nikel handles: the
    // private NKL1 contract carries the format and stride, and the mapper's
    // YCBCR_420_888/YV12 PLANE_LAYOUTS use the same planar offsets.  Parsing
    // it here keeps libui out of the composer process.
    NikelYuvLayout layout;
    if (!ParseNikelYuvLayout(handle->data + handle->numFds, handle->numInts, &layout)) {
        return false;
    }

    *out = FbdevYuvBuffer{};
    out->fd = handle->data[0];
    out->width = layout.width;
    out->height = layout.height;
    out->stridePx = layout.stridePx;
    out->pixelFormat = layout.pixelFormat;
    out->sizeBytes = layout.sizeBytes;
    out->yOffset = layout.yOffset;
    out->cbOffset = layout.cbOffset;
    out->crOffset = layout.crOffset;
    out->chromaStride = layout.chromaStride;
    out->chromaStep = layout.chromaStep;
    out->crFirst = layout.crFirst;
    out->requiredBytes = layout.requiredBytes;

    if (out->fd <= 0) {
        return false;
    }
    return true;
}

}  // namespace aidl::android::hardware::graphics::composer3::impl
