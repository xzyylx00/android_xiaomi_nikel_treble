/*
 * yv12-alloc-test: checks that the nikel allocator accepts the descriptor that
 * Codec2's software video decoders use for output blocks:
 *   HAL_PIXEL_FORMAT_YV12 (0x32315659), 384x240 (128-aligned width).
 *
 * Before the fix, allocate2() logged
 *   nikel-gralloc: allocate2: unsupported descriptor ... format=842094169
 * and returned UNSUPPORTED, so C2Soft*Dec failed with status 14 before
 * decoding a single frame.
 */

#include "allocator.h"

#include <aidl/android/hardware/graphics/allocator/BufferDescriptorInfo.h>
#include <aidl/android/hardware/graphics/common/BufferUsage.h>
#include <aidl/android/hardware/graphics/common/PixelFormat.h>

#include <stdio.h>
#include <string.h>

using aidl::android::hardware::graphics::allocator::BufferDescriptorInfo;
using aidl::android::hardware::graphics::allocator::impl::Allocator;
using aidl::android::hardware::graphics::common::BufferUsage;
using aidl::android::hardware::graphics::common::PixelFormat;

int main() {
    BufferDescriptorInfo desc{};
    desc.width = 384;
    desc.height = 240;
    desc.layerCount = 1;
    desc.format = PixelFormat::YV12;
    desc.usage = static_cast<BufferUsage>(0x33);
    desc.reservedSize = 0;
    const char* name = "c2-output";
    memcpy(desc.name.data(), name, strlen(name));

    std::shared_ptr<Allocator> allocator = ndk::SharedRefBase::make<Allocator>();
    bool supported = false;
    auto status = allocator->isSupported(desc, &supported);
    printf("isSupported(YV12 384x240) status_ok=%d supported=%d\n", status.isOk(), supported);
    if (!status.isOk() || !supported) {
        printf("FAIL\n");
        return 1;
    }
    printf("PASS\n");
    return 0;
}
