/*
 * nikel native mapper v5 (IMapper stable-C).
 *
 * The mapper understands the private nikel gralloc handle:
 *   data[0] = dmabuf fd; ints = magic/version/width/height/format/
 *   stride_px/usage_lo/usage_hi/size.
 *
 * Buffers are mapped with mmap() on the imported dmabuf fd.  All standard
 * metadata required by Gralloc5 clients (libui) is provided, including
 * WIDTH, HEIGHT, LAYER_COUNT, PIXEL_FORMAT_*, STRIDE, USAGE, ALLOCATION_SIZE,
 * PLANE_LAYOUTS/DATASPACE.
 */

#include <android/hardware/graphics/mapper/IMapper.h>
#include <android/hardware/graphics/mapper/utils/IMapperMetadataTypes.h>

#include <aidl/android/hardware/graphics/common/BlendMode.h>
#include <aidl/android/hardware/graphics/common/BufferUsage.h>
#include <aidl/android/hardware/graphics/common/Cta861_3.h>
#include <aidl/android/hardware/graphics/common/Dataspace.h>
#include <aidl/android/hardware/graphics/common/ExtendableType.h>
#include <aidl/android/hardware/graphics/common/PixelFormat.h>
#include <aidl/android/hardware/graphics/common/PlaneLayout.h>
#include <aidl/android/hardware/graphics/common/PlaneLayoutComponent.h>
#include <aidl/android/hardware/graphics/common/PlaneLayoutComponentType.h>
#include <aidl/android/hardware/graphics/common/Rect.h>
#include <aidl/android/hardware/graphics/common/Smpte2086.h>
#include <aidl/android/hardware/graphics/common/StandardMetadataType.h>

#include <cutils/native_handle.h>
#include <drm/drm_fourcc.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/dma-buf.h>
#include <unistd.h>

#include <android/log.h>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "nikel_gralloc_handle.h"

#define LOG_TAG "nikel-mapper"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

using namespace aidl::android::hardware::graphics::common;
using namespace android::hardware::graphics::mapper;
using namespace nikel::gralloc;

namespace {

constexpr const char* kStandardMetadataName =
        "android.hardware.graphics.common.StandardMetadataType";
constexpr const char* kCompressionName = "android.hardware.graphics.common.Compression";
constexpr const char* kInterlacedName = "android.hardware.graphics.common.Interlaced";
constexpr const char* kChromaSitingName = "android.hardware.graphics.common.ChromaSiting";
constexpr const char* kPlaneComponentName =
        "android.hardware.graphics.common.PlaneLayoutComponentType";

/* The Mali-T880 is not coherent with the CPU.  AHardwareBuffer CPU access
 * goes through IMapper lock()/unlock(); without DMA_BUF_IOCTL_SYNC the GPU
 * can read stale 64-byte cache lines from DRAM (visible as horizontal stripe
 * tearing in launcher icons).  Use the dma-buf ownership ioctl when the heap
 * supports it, and keep msync() as a fallback for older kernels. */
static int dmabufSync(int fd, uint64_t flags) {
    struct dma_buf_sync sync = {};
    sync.flags = flags;
    return ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
}

static void dmabufStartCpuAccess(int fd) {
    (void)dmabufSync(fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW);
}

struct Buffer {
    native_handle_t* handle = nullptr;
    int fd = -1;
    int32_t width = 0;
    int32_t height = 0;
    int32_t format = 0;
    int32_t stridePx = 0;
    uint64_t usage = 0;
    uint64_t size = 0;
    uint64_t id = 0;
    uint32_t layerCount = 1;
    void* map = MAP_FAILED;

    // Mutable standard metadata.
    Dataspace dataspace = Dataspace::UNKNOWN;
    BlendMode blendMode = BlendMode::INVALID;
    std::optional<Smpte2086> smpte2086;
    std::optional<Cta861_3> cta861_3;
};

// The mapper is dlopen()ed into every graphics client.  A process may destroy
// its last GraphicBuffer after C++ static destructors have run (for example
// binder pool threads or gui::ScreenCaptureResults at process exit), so a
// namespace-scope registry would already be destroyed when freeBuffer() is
// called.  That produced SIGSEGV / "pthread_mutex_lock called on a destroyed
// mutex" in screencap.  Keep both objects alive for the lifetime of the
// process instead; the kernel reclaims them at exit.
std::mutex& registryMutex() {
    static auto* mutex = new std::mutex;
    return *mutex;
}

std::map<const native_handle_t*, std::unique_ptr<Buffer>>& registry() {
    static auto* buffers = new std::map<const native_handle_t*, std::unique_ptr<Buffer>>;
    return *buffers;
}

Buffer* findBuffer(const native_handle_t* handle) {
    auto& buffers = registry();
    auto it = buffers.find(handle);
    return it == buffers.end() ? nullptr : it->second.get();
}

uint32_t fourccForFormat(int32_t format) {
    switch (format) {
        case kFormatRgba8888:
            return DRM_FORMAT_ABGR8888;  // memory R,G,B,A
        case kFormatRgbx8888:
        case kFormatImplementationDefined:
            return DRM_FORMAT_XBGR8888;  // memory R,G,B,X (Mesa fallback mapping)
        case kFormatRgbaFp16:
            return DRM_FORMAT_ABGR16161616F;
        case kFormatYcbcr420888:
            return DRM_FORMAT_YUV420;
        case kFormatYv12:
            // YV12 is Y + V + U in memory (V before U), unlike I420.
            return DRM_FORMAT_YVU420;
        case kFormatBlob:
            return DRM_FORMAT_R8;
        default:
            return 0;
    }
}

ExtendableType extendable(const char* name, int64_t value) {
    ExtendableType t;
    t.name = name;
    t.value = value;
    return t;
}

bool isStandardMetadata(const AIMapper_MetadataType& metadataType) {
    return metadataType.name != nullptr && strcmp(kStandardMetadataName, metadataType.name) == 0;
}

AIMapper_Error importBufferImpl(const native_handle_t* handle,
                                buffer_handle_t* outBufferHandle) {
    if (!handle || !outBufferHandle || handle->numFds < kNumFds ||
        handle->numInts < kNumInts || !isValid(handle)) {
        LOGE("importBuffer: bad handle");
        return AIMAPPER_ERROR_BAD_BUFFER;
    }

    native_handle_t* imported = native_handle_clone(handle);
    if (!imported) {
        LOGE("importBuffer: clone failed");
        return AIMAPPER_ERROR_NO_RESOURCES;
    }

    auto buffer = std::make_unique<Buffer>();
    buffer->handle = imported;
    buffer->fd = imported->data[0];
    buffer->width = intAt(imported, INT_WIDTH);
    buffer->height = intAt(imported, INT_HEIGHT);
    buffer->format = intAt(imported, INT_FORMAT);
    buffer->stridePx = intAt(imported, INT_STRIDE_PX);
    buffer->usage = usageAt(imported);
    buffer->size = static_cast<uint32_t>(intAt(imported, INT_SIZE));
    buffer->id = static_cast<uint32_t>(intAt(imported, INT_ID));
    buffer->layerCount = static_cast<uint32_t>(intAt(imported, INT_LAYER_COUNT));

    if (buffer->width <= 0 || buffer->height <= 0 || buffer->stridePx < buffer->width ||
        buffer->size == 0 || buffer->fd <= 0 || buffer->layerCount != 1) {
        LOGE("importBuffer: inconsistent handle %dx%d stride=%d size=%llu fd=%d", buffer->width,
             buffer->height, buffer->stridePx, (unsigned long long)buffer->size, buffer->fd);
        // Never close fd 0 here: it is stdio or an unrelated reused descriptor.
        for (int i = 0; i < imported->numFds; i++) {
            if (imported->data[i] > 0) ::close(imported->data[i]);
        }
        native_handle_delete(imported);
        return AIMAPPER_ERROR_BAD_BUFFER;
    }


    {
        std::lock_guard<std::mutex> lock(registryMutex());
        registry()[imported] = std::move(buffer);
    }

    *outBufferHandle = imported;
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error freeBufferImpl(buffer_handle_t handle) {
    std::lock_guard<std::mutex> lock(registryMutex());
    auto& buffers = registry();
    auto it = buffers.find(handle);
    if (it == buffers.end()) {
        LOGE("freeBuffer: unknown handle %p", handle);
        return AIMAPPER_ERROR_BAD_BUFFER;
    }
    Buffer* b = it->second.get();
    if (b->map != MAP_FAILED) {
        munmap(b->map, b->size);
    }
    // native_handle_close() would also close fd 0 if a producer ever sent it
    // as a "no fence"/invalid plane; fd 0 belongs to stdio and closing it lets
    // a later fence dup land on 0, where fdsan aborts on close().  Only close
    // real, positive descriptors that this handle owns.
    for (int i = 0; i < b->handle->numFds; i++) {
        if (b->handle->data[i] > 0) ::close(b->handle->data[i]);
    }
    native_handle_delete(b->handle);
    buffers.erase(it);
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error getTransportSizeImpl(buffer_handle_t handle, uint32_t* outNumFds,
                                    uint32_t* outNumInts) {
    if (!handle || !outNumFds || !outNumInts) return AIMAPPER_ERROR_BAD_BUFFER;
    *outNumFds = static_cast<uint32_t>(handle->numFds);
    *outNumInts = static_cast<uint32_t>(handle->numInts);
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error lockImpl(buffer_handle_t handle, uint64_t cpuUsage, ARect accessRegion,
                        int acquireFence, void** outData) {
    // Ownership of a real acquire fence transfers to the mapper, but some
    // callers use fd 0 as "no fence" (the composer/HWC path does).  Never
    // close fd 0: freeing stdin renumbers later fence fds to 0, which then
    // trips fdsan inside the vendor EGL/Panfrost close().
    if (acquireFence > 0) close(acquireFence);
    if (!outData) return AIMAPPER_ERROR_BAD_VALUE;
    if (cpuUsage == 0) {
        LOGE("lock: cpuUsage is zero");
        return AIMAPPER_ERROR_BAD_VALUE;
    }

    std::lock_guard<std::mutex> lock(registryMutex());
    Buffer* b = findBuffer(handle);
    if (!b) {
        LOGE("lock: unknown handle %p", handle);
        return AIMAPPER_ERROR_BAD_BUFFER;
    }

    if (accessRegion.left != 0 || accessRegion.top != 0 || accessRegion.right != 0 ||
        accessRegion.bottom != 0) {
        if (accessRegion.left < 0 || accessRegion.top < 0 ||
            accessRegion.right <= accessRegion.left || accessRegion.bottom <= accessRegion.top ||
            accessRegion.right > b->width || accessRegion.bottom > b->height) {
            LOGE("lock: invalid region [%d,%d,%d,%d] for %dx%d", accessRegion.left,
                 accessRegion.top, accessRegion.right, accessRegion.bottom, b->width, b->height);
            return AIMAPPER_ERROR_BAD_VALUE;
        }
    }

    if (b->map == MAP_FAILED) {
        void* p = mmap(nullptr, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, b->fd, 0);
        if (p == MAP_FAILED) {
            LOGE("lock: mmap(%llu) failed", (unsigned long long)b->size);
            return AIMAPPER_ERROR_NO_RESOURCES;
        }
        b->map = p;
    }
    dmabufStartCpuAccess(b->fd);
    *outData = b->map;
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error unlockImpl(buffer_handle_t handle, int* releaseFence) {
    if (releaseFence) *releaseFence = -1;
    std::lock_guard<std::mutex> lock(registryMutex());
    Buffer* b = findBuffer(handle);
    if (!b) {
        LOGE("unlock: unknown handle %p", handle);
        return AIMAPPER_ERROR_BAD_BUFFER;
    }
    if (dmabufSync(b->fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW) < 0 &&
        b->map != MAP_FAILED) {
        /* Older kernels/imported heaps may not implement the dma-buf sync
         * ioctl.  msync() is the best available cache clean/invalidate. */
        (void)msync(b->map, b->size, MS_SYNC);
    }
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error flushLockedBufferImpl(buffer_handle_t handle) {
    std::lock_guard<std::mutex> lock(registryMutex());
    Buffer* b = findBuffer(handle);
    if (!b) return AIMAPPER_ERROR_BAD_BUFFER;
    if (b->map != MAP_FAILED) {
        if (dmabufSync(b->fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE) < 0)
            (void)msync(b->map, b->size, MS_SYNC);
    }
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error rereadLockedBufferImpl(buffer_handle_t handle) {
    std::lock_guard<std::mutex> lock(registryMutex());
    Buffer* b = findBuffer(handle);
    if (!b) return AIMAPPER_ERROR_BAD_BUFFER;
    if (b->map != MAP_FAILED) {
        if (dmabufSync(b->fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ) < 0)
            (void)msync(b->map, b->size, MS_INVALIDATE | MS_SYNC);
    }
    return AIMAPPER_ERROR_NONE;
}

// Compile-time metadata provider.  `provide` encodes one value using the
// matching StandardMetadata<T>::value helper.
template <StandardMetadataType T, typename PROVIDE>
int32_t provideOne(const Buffer* b, PROVIDE&& provide) {
    if constexpr (T == StandardMetadataType::BUFFER_ID) {
        return provide(static_cast<uint64_t>(b->id));
    } else if constexpr (T == StandardMetadataType::NAME) {
        return provide(std::string("nikel-gralloc"));
    } else if constexpr (T == StandardMetadataType::WIDTH) {
        return provide(static_cast<uint64_t>(b->width));
    } else if constexpr (T == StandardMetadataType::HEIGHT) {
        return provide(static_cast<uint64_t>(b->height));
    } else if constexpr (T == StandardMetadataType::LAYER_COUNT) {
        return provide(static_cast<uint64_t>(b->layerCount));
    } else if constexpr (T == StandardMetadataType::PIXEL_FORMAT_REQUESTED) {
        return provide(static_cast<PixelFormat>(b->format));
    } else if constexpr (T == StandardMetadataType::PIXEL_FORMAT_FOURCC) {
        return provide(fourccForFormat(b->format));
    } else if constexpr (T == StandardMetadataType::PIXEL_FORMAT_MODIFIER) {
        return provide(static_cast<uint64_t>(0));  // DRM_FORMAT_MOD_LINEAR
    } else if constexpr (T == StandardMetadataType::USAGE) {
        return provide(static_cast<BufferUsage>(b->usage));
    } else if constexpr (T == StandardMetadataType::ALLOCATION_SIZE) {
        return provide(static_cast<uint64_t>(b->size));
    } else if constexpr (T == StandardMetadataType::PROTECTED_CONTENT) {
        return provide(static_cast<uint64_t>(0));
    } else if constexpr (T == StandardMetadataType::COMPRESSION) {
        return provide(extendable(kCompressionName, 0));
    } else if constexpr (T == StandardMetadataType::INTERLACED) {
        return provide(extendable(kInterlacedName, 0));
    } else if constexpr (T == StandardMetadataType::CHROMA_SITING) {
        return provide(extendable(kChromaSitingName, 0));
    } else if constexpr (T == StandardMetadataType::PLANE_LAYOUTS) {
        if (b->format == kFormatYcbcr420888 || b->format == kFormatYv12) {
            /* Planar YUV420: Y plane, then two half-resolution chroma planes.
             * YCBCR_420_888 is described as Y/Cb/Cr; YV12 stores Y/V/U, so the
             * chroma plane order and component labels differ.  Codec2's
             * software video decoders request YV12 for their output blocks. */
            const bool yv12 = (b->format == kFormatYv12);
            const int64_t stride = static_cast<int64_t>(b->stridePx);
            const int64_t chromaStride = stride / 2;
            const int64_t ySize = stride * b->height;
            const int64_t cSize = chromaStride * (b->height / 2);
            PlaneLayout y;
            y.components = {PlaneLayoutComponent{
                    extendable(kPlaneComponentName,
                               static_cast<int64_t>(PlaneLayoutComponentType::Y)),
                    0, 8}};
            y.offsetInBytes = 0;
            y.sampleIncrementInBits = 8;
            y.strideInBytes = stride;
            y.widthInSamples = b->width;
            y.heightInSamples = b->height;
            y.totalSizeInBytes = ySize;
            y.horizontalSubsampling = 1;
            y.verticalSubsampling = 1;
            PlaneLayout first;
            first.components = {PlaneLayoutComponent{
                    extendable(kPlaneComponentName,
                               static_cast<int64_t>(
                                       yv12 ? PlaneLayoutComponentType::CR
                                            : PlaneLayoutComponentType::CB)),
                    0, 8}};
            first.offsetInBytes = ySize;
            first.sampleIncrementInBits = 8;
            first.strideInBytes = chromaStride;
            first.widthInSamples = b->width / 2;
            first.heightInSamples = b->height / 2;
            first.totalSizeInBytes = cSize;
            first.horizontalSubsampling = 2;
            first.verticalSubsampling = 2;
            PlaneLayout second = first;
            second.components = {PlaneLayoutComponent{
                    extendable(kPlaneComponentName,
                               static_cast<int64_t>(
                                       yv12 ? PlaneLayoutComponentType::CB
                                            : PlaneLayoutComponentType::CR)),
                    0, 8}};
            second.offsetInBytes = ySize + cSize;
            return provide(std::vector<PlaneLayout>{y, first, second});
        }
        if (b->format == kFormatBlob) {
            /* JPEG/BLOB: one byte-addressable plane sized by the allocation. */
            PlaneLayout blob;
            blob.offsetInBytes = 0;
            blob.sampleIncrementInBits = 8;
            blob.strideInBytes = static_cast<int64_t>(b->size);
            blob.widthInSamples = b->width;
            blob.heightInSamples = b->height;
            blob.totalSizeInBytes = static_cast<int64_t>(b->size);
            blob.horizontalSubsampling = 1;
            blob.verticalSubsampling = 1;
            return provide(std::vector<PlaneLayout>{blob});
        }
        PlaneLayout layout;
        layout.components = {
                PlaneLayoutComponent{extendable(kPlaneComponentName,
                                                static_cast<int64_t>(PlaneLayoutComponentType::R)),
                                     0, 8},
                PlaneLayoutComponent{extendable(kPlaneComponentName,
                                                static_cast<int64_t>(PlaneLayoutComponentType::G)),
                                     8, 8},
                PlaneLayoutComponent{extendable(kPlaneComponentName,
                                                static_cast<int64_t>(PlaneLayoutComponentType::B)),
                                     16, 8},
                PlaneLayoutComponent{extendable(kPlaneComponentName,
                                                static_cast<int64_t>(PlaneLayoutComponentType::A)),
                                     24, 8},
        };
        layout.offsetInBytes = 0;
        layout.sampleIncrementInBits = 32;
        layout.strideInBytes = static_cast<int64_t>(b->stridePx) * 4;
        layout.widthInSamples = b->width;
        layout.heightInSamples = b->height;
        layout.totalSizeInBytes = static_cast<int64_t>(b->size);
        layout.horizontalSubsampling = 1;
        layout.verticalSubsampling = 1;
        return provide(std::vector<PlaneLayout>{layout});
    } else if constexpr (T == StandardMetadataType::CROP) {
        Rect crop;
        crop.left = 0;
        crop.top = 0;
        crop.right = b->width;
        crop.bottom = b->height;
        return provide(std::vector<Rect>{crop});
    } else if constexpr (T == StandardMetadataType::DATASPACE) {
        return provide(b->dataspace);
    } else if constexpr (T == StandardMetadataType::BLEND_MODE) {
        return provide(b->blendMode);
    } else if constexpr (T == StandardMetadataType::SMPTE2086) {
        return provide(b->smpte2086);
    } else if constexpr (T == StandardMetadataType::CTA861_3) {
        return provide(b->cta861_3);
    } else if constexpr (T == StandardMetadataType::SMPTE2094_10 ||
                         T == StandardMetadataType::SMPTE2094_40) {
        return provide(std::optional<std::vector<uint8_t>>{});
    } else if constexpr (T == StandardMetadataType::STRIDE) {
        return provide(static_cast<uint32_t>(b->stridePx));
    } else {
        return -AIMAPPER_ERROR_UNSUPPORTED;
    }
}

int32_t getStandardMetadataImpl(buffer_handle_t handle, int64_t typeRaw, void* outData,
                                size_t outDataSize) {
    std::lock_guard<std::mutex> lock(registryMutex());
    Buffer* b = findBuffer(handle);
    if (!b) return -AIMAPPER_ERROR_BAD_BUFFER;
    auto provider = [&]<StandardMetadataType T>(auto&& provide) -> int32_t {
        return provideOne<T>(b, [&](const auto& value) -> int32_t {
            return StandardMetadata<T>::value::encode(value, outData, outDataSize);
        });
    };
    return provideStandardMetadata(static_cast<StandardMetadataType>(typeRaw), outData, outDataSize,
                                   provider);
}

int32_t getMetadataImpl(buffer_handle_t handle, AIMapper_MetadataType type, void* outData,
                        size_t outDataSize) {
    if (isStandardMetadata(type)) {
        return getStandardMetadataImpl(handle, type.value, outData, outDataSize);
    }
    return -AIMAPPER_ERROR_UNSUPPORTED;
}

AIMapper_Error setStandardMetadataImpl(buffer_handle_t handle, int64_t typeRaw,
                                       const void* metadata, size_t metadataSize) {
    std::lock_guard<std::mutex> lock(registryMutex());
    Buffer* b = findBuffer(handle);
    if (!b) return AIMAPPER_ERROR_BAD_BUFFER;
    switch (static_cast<StandardMetadataType>(typeRaw)) {
        case StandardMetadataType::DATASPACE: {
            auto value = StandardMetadata<StandardMetadataType::DATASPACE>::value::decode(
                    metadata, metadataSize);
            if (!value) return AIMAPPER_ERROR_BAD_VALUE;
            b->dataspace = *value;
            return AIMAPPER_ERROR_NONE;
        }
        case StandardMetadataType::BLEND_MODE: {
            auto value = StandardMetadata<StandardMetadataType::BLEND_MODE>::value::decode(
                    metadata, metadataSize);
            if (!value) return AIMAPPER_ERROR_BAD_VALUE;
            b->blendMode = *value;
            return AIMAPPER_ERROR_NONE;
        }
        case StandardMetadataType::SMPTE2086: {
            auto value = StandardMetadata<StandardMetadataType::SMPTE2086>::value::decode(
                    metadata, metadataSize);
            if (!value) return AIMAPPER_ERROR_BAD_VALUE;
            b->smpte2086 = *value;
            return AIMAPPER_ERROR_NONE;
        }
        case StandardMetadataType::CTA861_3: {
            auto value = StandardMetadata<StandardMetadataType::CTA861_3>::value::decode(
                    metadata, metadataSize);
            if (!value) return AIMAPPER_ERROR_BAD_VALUE;
            b->cta861_3 = *value;
            return AIMAPPER_ERROR_NONE;
        }
        // Read-only metadata.
        case StandardMetadataType::BUFFER_ID:
        case StandardMetadataType::NAME:
        case StandardMetadataType::WIDTH:
        case StandardMetadataType::HEIGHT:
        case StandardMetadataType::LAYER_COUNT:
        case StandardMetadataType::PIXEL_FORMAT_REQUESTED:
        case StandardMetadataType::PIXEL_FORMAT_FOURCC:
        case StandardMetadataType::PIXEL_FORMAT_MODIFIER:
        case StandardMetadataType::USAGE:
        case StandardMetadataType::ALLOCATION_SIZE:
        case StandardMetadataType::PROTECTED_CONTENT:
        case StandardMetadataType::COMPRESSION:
        case StandardMetadataType::INTERLACED:
        case StandardMetadataType::CHROMA_SITING:
        case StandardMetadataType::PLANE_LAYOUTS:
        case StandardMetadataType::CROP:
        case StandardMetadataType::SMPTE2094_10:
        case StandardMetadataType::SMPTE2094_40:
        case StandardMetadataType::STRIDE:
            return AIMAPPER_ERROR_BAD_VALUE;
        default:
            return AIMAPPER_ERROR_UNSUPPORTED;
    }
}

AIMapper_Error setMetadataImpl(buffer_handle_t handle, AIMapper_MetadataType type,
                               const void* metadata, size_t metadataSize) {
    if (isStandardMetadata(type)) {
        return setStandardMetadataImpl(handle, type.value, metadata, metadataSize);
    }
    return AIMAPPER_ERROR_UNSUPPORTED;
}

constexpr AIMapper_MetadataTypeDescription describeStandard(StandardMetadataType type,
                                                            bool gettable, bool settable) {
    return {{kStandardMetadataName, static_cast<int64_t>(type)}, nullptr, gettable, settable, {0}};
}

AIMapper_Error listSupportedMetadataTypesImpl(const AIMapper_MetadataTypeDescription** outList,
                                              size_t* outCount) {
    static constexpr AIMapper_MetadataTypeDescription kTypes[] = {
            describeStandard(StandardMetadataType::BUFFER_ID, true, false),
            describeStandard(StandardMetadataType::NAME, true, false),
            describeStandard(StandardMetadataType::WIDTH, true, false),
            describeStandard(StandardMetadataType::HEIGHT, true, false),
            describeStandard(StandardMetadataType::LAYER_COUNT, true, false),
            describeStandard(StandardMetadataType::PIXEL_FORMAT_REQUESTED, true, false),
            describeStandard(StandardMetadataType::PIXEL_FORMAT_FOURCC, true, false),
            describeStandard(StandardMetadataType::PIXEL_FORMAT_MODIFIER, true, false),
            describeStandard(StandardMetadataType::USAGE, true, false),
            describeStandard(StandardMetadataType::ALLOCATION_SIZE, true, false),
            describeStandard(StandardMetadataType::PROTECTED_CONTENT, true, false),
            describeStandard(StandardMetadataType::COMPRESSION, true, false),
            describeStandard(StandardMetadataType::INTERLACED, true, false),
            describeStandard(StandardMetadataType::CHROMA_SITING, true, false),
            describeStandard(StandardMetadataType::PLANE_LAYOUTS, true, false),
            describeStandard(StandardMetadataType::CROP, true, false),
            describeStandard(StandardMetadataType::DATASPACE, true, true),
            describeStandard(StandardMetadataType::BLEND_MODE, true, true),
            describeStandard(StandardMetadataType::SMPTE2086, true, true),
            describeStandard(StandardMetadataType::CTA861_3, true, true),
            describeStandard(StandardMetadataType::SMPTE2094_10, true, false),
            describeStandard(StandardMetadataType::SMPTE2094_40, true, false),
            describeStandard(StandardMetadataType::STRIDE, true, false),
    };
    *outList = kTypes;
    *outCount = sizeof(kTypes) / sizeof(kTypes[0]);
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error dumpBufferImpl(buffer_handle_t handle,
                              AIMapper_DumpBufferCallback dumpBufferCallback, void* context) {
    if (!handle || !dumpBufferCallback) return AIMAPPER_ERROR_BAD_BUFFER;
    static constexpr StandardMetadataType kDumped[] = {
            StandardMetadataType::BUFFER_ID,
            StandardMetadataType::NAME,
            StandardMetadataType::WIDTH,
            StandardMetadataType::HEIGHT,
            StandardMetadataType::LAYER_COUNT,
            StandardMetadataType::PIXEL_FORMAT_REQUESTED,
            StandardMetadataType::PIXEL_FORMAT_FOURCC,
            StandardMetadataType::PIXEL_FORMAT_MODIFIER,
            StandardMetadataType::USAGE,
            StandardMetadataType::ALLOCATION_SIZE,
            StandardMetadataType::PROTECTED_CONTENT,
            StandardMetadataType::COMPRESSION,
            StandardMetadataType::INTERLACED,
            StandardMetadataType::CHROMA_SITING,
            StandardMetadataType::PLANE_LAYOUTS,
            StandardMetadataType::DATASPACE,
            StandardMetadataType::BLEND_MODE,
    };
    std::vector<uint8_t> scratch(1024);
    for (StandardMetadataType type : kDumped) {
        int32_t size = getStandardMetadataImpl(handle, static_cast<int64_t>(type),
                                               scratch.data(), scratch.size());
        if (size < 0) {
            if (-size == AIMAPPER_ERROR_UNSUPPORTED) continue;
            return AIMAPPER_ERROR_BAD_BUFFER;
        }
        if (static_cast<size_t>(size) > scratch.size()) {
            scratch.resize(size);
            size = getStandardMetadataImpl(handle, static_cast<int64_t>(type), scratch.data(),
                                           scratch.size());
            if (size < 0) return AIMAPPER_ERROR_BAD_BUFFER;
        }
        AIMapper_MetadataType metadataType{kStandardMetadataName, static_cast<int64_t>(type)};
        dumpBufferCallback(context, metadataType, scratch.data(), static_cast<size_t>(size));
    }
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error dumpAllBuffersImpl(AIMapper_BeginDumpBufferCallback beginDumpBufferCallback,
                                  AIMapper_DumpBufferCallback dumpBufferCallback, void* context) {
    if (!beginDumpBufferCallback || !dumpBufferCallback) return AIMAPPER_ERROR_BAD_VALUE;
    std::vector<buffer_handle_t> handles;
    {
        std::lock_guard<std::mutex> lock(registryMutex());
        auto& buffers = registry();
        handles.reserve(buffers.size());
        for (const auto& entry : buffers) handles.push_back(entry.first);
    }
    for (buffer_handle_t handle : handles) {
        beginDumpBufferCallback(context);
        AIMapper_Error err = dumpBufferImpl(handle, dumpBufferCallback, context);
        if (err != AIMAPPER_ERROR_NONE) return err;
    }
    return AIMAPPER_ERROR_NONE;
}

AIMapper_Error getReservedRegionImpl(buffer_handle_t handle, void** outReservedRegion,
                                     uint64_t* outReservedSize) {
    if (!handle || !outReservedRegion || !outReservedSize) return AIMAPPER_ERROR_BAD_BUFFER;
    *outReservedRegion = nullptr;
    *outReservedSize = 0;
    return AIMAPPER_ERROR_NONE;
}

AIMapper gMapper = {
        .version = AIMAPPER_VERSION_5,
        .v5 =
                {
                        .importBuffer = importBufferImpl,
                        .freeBuffer = freeBufferImpl,
                        .getTransportSize = getTransportSizeImpl,
                        .lock = lockImpl,
                        .unlock = unlockImpl,
                        .flushLockedBuffer = flushLockedBufferImpl,
                        .rereadLockedBuffer = rereadLockedBufferImpl,
                        .getMetadata = getMetadataImpl,
                        .getStandardMetadata = getStandardMetadataImpl,
                        .setMetadata = setMetadataImpl,
                        .setStandardMetadata = setStandardMetadataImpl,
                        .listSupportedMetadataTypes = listSupportedMetadataTypesImpl,
                        .dumpBuffer = dumpBufferImpl,
                        .dumpAllBuffers = dumpAllBuffersImpl,
                        .getReservedRegion = getReservedRegionImpl,
                },
};

}  // namespace

extern "C" uint32_t ANDROID_HAL_STABLEC_VERSION = AIMAPPER_VERSION_5;
extern "C" uint32_t ANDROID_HAL_MAPPER_VERSION = AIMAPPER_VERSION_5;

extern "C" AIMapper_Error AIMapper_loadIMapper(AIMapper** outImplementation) {
    if (!outImplementation) return AIMAPPER_ERROR_UNSUPPORTED;
    *outImplementation = &gMapper;
    LOGI("nikel mapper v5 loaded (dma-buf, handle numFds=1 numInts=%d)", kNumInts);
    return AIMAPPER_ERROR_NONE;
}
