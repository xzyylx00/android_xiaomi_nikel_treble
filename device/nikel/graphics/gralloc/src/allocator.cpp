/*
 * nikel AIDL graphics allocator (android.hardware.graphics.allocator V2).
 *
 * Backed by /dev/dma_heap/system.  The returned handles use the shared nikel
 * layout documented in src/nikel_gralloc_handle.h:
 *   numFds = 1, data[0] = dmabuf fd
 *   ints   = magic/version/width/height/format/stride_px/usage_lo/usage_hi/size
 *
 * AllocationResult.stride is in PIXELS.
 */

#include "allocator.h"

#include <aidl/android/hardware/common/NativeHandle.h>
#include <aidl/android/hardware/graphics/allocator/AllocationError.h>
#include <aidl/android/hardware/graphics/common/BufferUsage.h>
#include <aidl/android/hardware/graphics/common/ExtendableType.h>
#include <aidl/android/hardware/graphics/common/PixelFormat.h>

#include <android/binder_auto_utils.h>

#include <cutils/native_handle.h>
#include <linux/dma-heap.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>

#include <android/log.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <string>
#include <vector>

#include "nikel_gralloc_handle.h"

#define LOG_TAG "nikel-gralloc"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

using aidl::android::hardware::common::NativeHandle;
using aidl::android::hardware::graphics::allocator::AllocationError;
using aidl::android::hardware::graphics::allocator::AllocationResult;
using aidl::android::hardware::graphics::allocator::BnAllocator;
using aidl::android::hardware::graphics::allocator::BufferDescriptorInfo;
using aidl::android::hardware::graphics::common::ExtendableType;
using aidl::android::hardware::graphics::common::PixelFormat;

using namespace nikel::gralloc;

namespace aidl::android::hardware::graphics::allocator::impl {
namespace {

constexpr const char* kDataspaceMetadataName = "android.hardware.graphics.common.Dataspace";

std::atomic<uint64_t> gNextBufferId{1};

ndk::ScopedAStatus toBinderStatus(AllocationError error) {
    return ndk::ScopedAStatus::fromServiceSpecificError(static_cast<int32_t>(error));
}

bool validateDescriptor(const BufferDescriptorInfo& d) {
    if (d.width <= 0 || d.height <= 0) return false;
    if (d.layerCount != 1) return false;
    if (d.format != PixelFormat::RGBA_8888 && d.format != PixelFormat::RGBX_8888 &&
        d.format != PixelFormat::RGBA_FP16 &&
        d.format != PixelFormat::IMPLEMENTATION_DEFINED &&
        d.format != PixelFormat::YCBCR_420_888 &&
        d.format != PixelFormat::YV12 &&
        d.format != PixelFormat::BLOB)
        return false;
    if (d.reservedSize != 0) return false;
    for (const ExtendableType& option : d.additionalOptions) {
        // A dataspace option is safe to accept (the mapper defaults to
        // UNKNOWN).  Anything else changes the meaning of the allocation.
        if (option.name != kDataspaceMetadataName) return false;
    }
    return true;
}

// Convert the local native_handle_t into the AIDL transport type.  The fd is
// duplicated so the caller owns an independent descriptor.
NativeHandle toAidlHandle(const native_handle_t* handle) {
    NativeHandle out;
    out.fds.reserve(handle->numFds);
    for (int i = 0; i < handle->numFds; i++) {
        // Keep transport fds out of the stdio range.  A dup() can return 0
        // when stdin was closed; handing fd 0 to binder then closing it is
        // how a later fence dup ends up on 0 and trips fdsan.
        int fd = handle->data[i];
        int dupFd = fd > 0 ? fcntl(fd, F_DUPFD_CLOEXEC, 3) : -1;
        if (dupFd <= 0 && fd > 0) {
            dupFd = dup(fd);
            if (dupFd == 0) {
                int hi = fcntl(0, F_DUPFD_CLOEXEC, 3);
                ::close(0);
                dupFd = hi > 0 ? hi : -1;
            }
        }
        out.fds.emplace_back(dupFd);
    }
    out.ints.assign(handle->data + handle->numFds,
                    handle->data + handle->numFds + handle->numInts);
    return out;
}

// Close only real descriptors; never close fd 0 as if it were an allocation.
void closeHandleFds(native_handle_t* handle) {
    if (handle == nullptr) return;
    for (int i = 0; i < handle->numFds; i++) {
        if (handle->data[i] > 0) ::close(handle->data[i]);
    }
}

// Allocate one dmabuf and wrap it in a nikel native_handle_t.
ndk::ScopedAStatus allocateOne(const BufferDescriptorInfo& d, int32_t stridePx, uint64_t size,
                               const std::string& name, native_handle_t** outHandle) {
    struct dma_heap_allocation_data req = {
            .len = size,
            .fd = 0,
            .fd_flags = O_RDWR | O_CLOEXEC,
            .heap_flags = 0,
    };

    /* GPU_SAMPLED_IMAGE buffers are often filled by the CPU and then
     * sampled by the non-coherent Mali-T880.  The cached system heap keeps
     * dirty 64-byte lines in the CPU cache until DMA_BUF_IOCTL_SYNC, and the
     * older heap implementation does not reliably provide that ownership
     * ioctl.  Allocate GPU-sampled buffers from the uncached heap so the CPU
     * writes are immediately visible to the GPU. */
    /* Only the small, purely GPU_SAMPLED icon buffers need the uncached
     * heap.  Applying it to every GPU_SAMPLED_IMAGE allocation also caught
     * full-screen UI/composition surfaces (usage 0xb00/0x933), making touch
     * and scrolling visibly sluggish.  Keep those on the cached system heap;
     * the mapper's DMA_BUF_IOCTL_SYNC handles their CPU/GPU handoff. */
    const uint64_t usage = static_cast<uint64_t>(d.usage);
    const bool gpu_sampled =
            usage == 0x100ULL && d.width <= 512 && d.height <= 512;
    const char* heap_path = gpu_sampled ? "/dev/dma_heap/system-uncached"
                                        : "/dev/dma_heap/system";
    int heap = open(heap_path, O_RDONLY | O_CLOEXEC);
    if (heap < 0 && gpu_sampled) {
        LOGE("open %s failed: %s; falling back to system heap", heap_path, strerror(errno));
        heap_path = "/dev/dma_heap/system";
        heap = open(heap_path, O_RDONLY | O_CLOEXEC);
    }
    if (heap < 0) {
        LOGE("open %s failed: %s", heap_path, strerror(errno));
        return toBinderStatus(AllocationError::NO_RESOURCES);
    }
    int ret = ioctl(heap, DMA_HEAP_IOCTL_ALLOC, &req);
    int saved = errno;
    close(heap);
    if (ret < 0) {
        LOGE("DMA_HEAP_IOCTL_ALLOC(%llu) failed: %s", (unsigned long long)size, strerror(saved));
        return toBinderStatus(AllocationError::NO_RESOURCES);
    }

    native_handle_t* h = native_handle_create(kNumFds, kNumInts);
    if (!h) {
        close(req.fd);
        return toBinderStatus(AllocationError::NO_RESOURCES);
    }

    h->data[0] = static_cast<int>(req.fd);
    h->data[kNumFds + INT_MAGIC] = static_cast<int32_t>(kHandleMagic);
    h->data[kNumFds + INT_VERSION] = kHandleVersion;
    h->data[kNumFds + INT_WIDTH] = d.width;
    h->data[kNumFds + INT_HEIGHT] = d.height;
    h->data[kNumFds + INT_FORMAT] = static_cast<int32_t>(d.format);
    h->data[kNumFds + INT_STRIDE_PX] = stridePx;
    setUsage(h, static_cast<uint64_t>(d.usage));
    h->data[kNumFds + INT_SIZE] = static_cast<int32_t>(size);
    h->data[kNumFds + INT_ID] = static_cast<int32_t>(gNextBufferId.fetch_add(1));
    h->data[kNumFds + INT_LAYER_COUNT] = d.layerCount;

    LOGI("allocated '%s' %dx%d fmt=%d stride=%d size=%llu usage=0x%llx fd=%d heap=%s", name.c_str(),
         d.width, d.height, static_cast<int32_t>(d.format), stridePx,
         (unsigned long long)size, (unsigned long long)static_cast<uint64_t>(d.usage), req.fd, heap_path);

    *outHandle = h;
    return ndk::ScopedAStatus::ok();
}

}  // namespace

ndk::ScopedAStatus Allocator::allocate(const std::vector<uint8_t>& /*descriptor*/, int32_t /*count*/,
                                       AllocationResult* /*outResult*/) {
    // The deprecated gralloc4 byte-descriptor encoding is not implemented.
    // V2 clients (libui on Android 15) use allocate2().
    LOGE("allocate() (gralloc4 byte descriptor) is unsupported; use allocate2()");
    return toBinderStatus(AllocationError::UNSUPPORTED);
}

ndk::ScopedAStatus Allocator::allocate2(const BufferDescriptorInfo& descriptor, int32_t count,
                                        AllocationResult* outResult) {
    if (!outResult || count <= 0) {
        return toBinderStatus(AllocationError::BAD_DESCRIPTOR);
    }
    BufferDescriptorInfo d = descriptor;
    d.name[sizeof(d.name) - 1] = 0;  // defensive null-terminate
    if (!validateDescriptor(d)) {
        LOGE("allocate2: unsupported descriptor %dx%d layers=%d format=%d reserved=%lld",
             d.width, d.height, d.layerCount, static_cast<int32_t>(d.format),
             (long long)d.reservedSize);
        return toBinderStatus(AllocationError::UNSUPPORTED);
    }

    const int32_t bpp = bytesPerPixel(static_cast<int32_t>(d.format));
    const int32_t stridePx = alignStridePixels(d.width);
    const uint64_t size = static_cast<uint64_t>(stridePx) * static_cast<uint64_t>(d.height) *
                          static_cast<uint64_t>(bpp);
    if (size == 0 || size > UINT32_MAX) {
        return toBinderStatus(AllocationError::UNSUPPORTED);
    }

    std::string name(reinterpret_cast<const char*>(d.name.data()));
    std::vector<native_handle_t*> handles(count, nullptr);
    for (int32_t i = 0; i < count; i++) {
        ndk::ScopedAStatus status = allocateOne(d, stridePx, size, name, &handles[i]);
        if (!status.isOk()) {
            for (int32_t j = 0; j < i; j++) {
                closeHandleFds(handles[j]);
                native_handle_delete(handles[j]);
            }
            return status;
        }
    }

    outResult->stride = stridePx;
    outResult->buffers.clear();
    outResult->buffers.reserve(count);
    for (int32_t i = 0; i < count; i++) {
        outResult->buffers.push_back(toAidlHandle(handles[i]));
        closeHandleFds(handles[i]);
        native_handle_delete(handles[i]);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Allocator::isSupported(const BufferDescriptorInfo& descriptor,
                                          bool* outResult) {
    if (!outResult) return toBinderStatus(AllocationError::BAD_DESCRIPTOR);
    BufferDescriptorInfo d = descriptor;
    d.name[sizeof(d.name) - 1] = 0;
    *outResult = validateDescriptor(d);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Allocator::getIMapperLibrarySuffix(std::string* outResult) {
    if (!outResult) return toBinderStatus(AllocationError::BAD_DESCRIPTOR);
    *outResult = "nikel";
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::graphics::allocator::impl
