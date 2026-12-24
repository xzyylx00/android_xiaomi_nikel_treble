/*
 * yv12-test: regression test for the Codec2 software video decoders.
 *
 * Every c2.android.*.decoder allocates its output graphic blocks as
 * HAL_PIXEL_FORMAT_YV12 (0x32315659).  Before YV12 support existed in the
 * nikel allocator, that allocation failed with
 *   nikel-gralloc: allocate2: unsupported descriptor ... format=842094169
 * and C2Soft*Dec reported "fetchGraphicBlock for Output failed with status 14"
 * before the first frame was decoded.
 *
 * This test checks both halves of the fix without touching /vendor:
 *   1. (see yv12-alloc-test) Allocator::isSupported() accepts a YV12 descriptor.
 *   2. mapper.nikel.so imports a YV12 buffer, reports DRM_FORMAT_YVU420 and
 *      Y/CR/CB plane layouts (Y then V then U), and locks it.
 *
 * The buffer used for the mapper half is a real RGBA allocation taken from the
 * live allocator service and rewritten to YV12, because the running vendor
 * allocator on the device still rejects YV12.  Point argv[1] at a patched
 * mapper.nikel.so to exercise the new code.
 */

#include "gbuf_shim.h"

#include <android/hardware/graphics/mapper/IMapper.h>
#include <android/hardware/graphics/mapper/utils/IMapperMetadataTypes.h>

#include <aidl/android/hardware/graphics/common/ExtendableType.h>
#include <aidl/android/hardware/graphics/common/PixelFormat.h>
#include <aidl/android/hardware/graphics/common/PlaneLayoutComponentType.h>

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>


using aidl::android::hardware::graphics::common::PixelFormat;
using android::hardware::graphics::mapper::StandardMetadata;
using android::hardware::graphics::mapper::StandardMetadataType;
using aidl::android::hardware::graphics::common::ExtendableType;
using aidl::android::hardware::graphics::common::PlaneLayoutComponentType;

namespace {

constexpr int32_t kFormatYv12 = 0x32315659;
constexpr uint32_t kWidth = 320;
constexpr uint32_t kHeight = 240;
constexpr uint64_t kUsage = 0x00000003u | 0x00000030u;  // SW_READ/WRITE_OFTEN

AIMapper* loadMapper(const char* path) {
    void* so = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!so) {
        fprintf(stderr, "dlopen %s failed: %s\n", path, dlerror());
        return nullptr;
    }
    auto load = reinterpret_cast<AIMapper_Error (*)(AIMapper**)>(dlsym(so, "AIMapper_loadIMapper"));
    if (!load) {
        fprintf(stderr, "dlsym(AIMapper_loadIMapper) failed: %s\n", dlerror());
        return nullptr;
    }
    AIMapper* mapper = nullptr;
    AIMapper_Error e = load(&mapper);
    if (e != AIMAPPER_ERROR_NONE || !mapper) {
        fprintf(stderr, "AIMapper_loadIMapper: %d\n", e);
        return nullptr;
    }
    return mapper;
}

int32_t componentValue(const ExtendableType& type) {
    return static_cast<int32_t>(type.value);
}

}  // namespace

int main(int argc, char** argv) {
    const char* mapperPath = argc > 1 ? argv[1] : "/vendor/lib64/hw/mapper.nikel.so";
    int failures = 0;

    // ---- mapper half -------------------------------------------------------
    android::GraphicBufferAllocator& gbAllocator = android::GraphicBufferAllocator::get();
    buffer_handle_t handle = nullptr;
    uint32_t stride = 0;
    android::status_t err = gbAllocator.allocate(kWidth, kHeight, android::PIXEL_FORMAT_RGBA_8888,
                                                 /*layerCount=*/1, kUsage, &handle, &stride,
                                                 "yv12-test");
    if (err != 0 || handle == nullptr) {
        fprintf(stderr, "GraphicBufferAllocator::allocate failed: %d (%s)\n", err, strerror(-err));
        return 1;
    }

    // The nikel handle stores the pixel format as data[numFds + INT_FORMAT].
    constexpr int kNumFds = 1;
    constexpr int kIntFormat = 4;
    native_handle_t* mutableHandle = const_cast<native_handle_t*>(handle);
    mutableHandle->data[kNumFds + kIntFormat] = kFormatYv12;

    AIMapper* mapper = loadMapper(mapperPath);
    if (!mapper) {
        gbAllocator.free(handle);
        return 1;
    }

    buffer_handle_t imported = nullptr;
    AIMapper_Error e = mapper->v5.importBuffer(mutableHandle, &imported);
    if (e != AIMAPPER_ERROR_NONE || !imported) {
        fprintf(stderr, "mapper importBuffer failed: %d\n", e);
        gbAllocator.free(handle);
        return 1;
    }

    constexpr const char* kStd = "android.hardware.graphics.common.StandardMetadataType";
    uint8_t buf[4096];
    auto getMetadata = [&](StandardMetadataType type, int32_t* outLen) -> const uint8_t* {
        AIMapper_MetadataType mt{kStd, static_cast<int64_t>(type)};
        int32_t n = mapper->v5.getMetadata(imported, mt, buf, sizeof(buf));
        if (n <= 0) return nullptr;
        *outLen = n;
        return buf;
    };

    int32_t n = 0;
    if (const uint8_t* p = getMetadata(StandardMetadataType::PIXEL_FORMAT_FOURCC, &n)) {
        auto value = StandardMetadata<StandardMetadataType::PIXEL_FORMAT_FOURCC>::value::decode(
                buf, static_cast<size_t>(n));
        if (value) {
            printf("fourcc = 0x%08x (want DRM_FORMAT_YVU420 0x%08x)\n", *value, 0x32315659u);
            if (*value != 0x32315659u) failures++;
        } else {
            printf("fourcc decode FAILED (%d bytes)\n", n);
            failures++;
        }
    } else {
        printf("fourcc metadata missing\n");
        failures++;
    }

    if (const uint8_t* p = getMetadata(StandardMetadataType::PLANE_LAYOUTS, &n)) {
        auto layouts = StandardMetadata<StandardMetadataType::PLANE_LAYOUTS>::value::decode(
                buf, static_cast<size_t>(n));
        if (!layouts || layouts->size() != 3) {
            printf("plane layout decode FAILED (%d layouts, %d bytes)\n",
                   layouts ? static_cast<int>(layouts->size()) : -1, n);
            failures++;
        } else {
            const auto& y = (*layouts)[0];
            const auto& v = (*layouts)[1];
            const auto& u = (*layouts)[2];
            const int64_t ySize = static_cast<int64_t>(stride) * kHeight;
            const int64_t cSize = (static_cast<int64_t>(stride) / 2) * (kHeight / 2);
            printf("plane0 Y  off=%lld stride=%lld size=%lld\n", (long long)y.offsetInBytes,
                   (long long)y.strideInBytes, (long long)y.totalSizeInBytes);
            printf("plane1 %s off=%lld stride=%lld size=%lld\n",
                   componentValue(v.components[0].type) ==
                                   static_cast<int32_t>(PlaneLayoutComponentType::CR)
                           ? "V(CR)"
                           : "?",
                   (long long)v.offsetInBytes, (long long)v.strideInBytes,
                   (long long)v.totalSizeInBytes);
            printf("plane2 %s off=%lld stride=%lld size=%lld\n",
                   componentValue(u.components[0].type) ==
                                   static_cast<int32_t>(PlaneLayoutComponentType::CB)
                           ? "U(CB)"
                           : "?",
                   (long long)u.offsetInBytes, (long long)u.strideInBytes,
                   (long long)u.totalSizeInBytes);
            if (y.offsetInBytes != 0 || y.strideInBytes != static_cast<int64_t>(stride) ||
                v.offsetInBytes != ySize ||
                componentValue(v.components[0].type) !=
                        static_cast<int32_t>(PlaneLayoutComponentType::CR) ||
                u.offsetInBytes != ySize + cSize ||
                componentValue(u.components[0].type) !=
                        static_cast<int32_t>(PlaneLayoutComponentType::CB) ||
                v.strideInBytes != static_cast<int64_t>(stride) / 2 ||
                u.strideInBytes != static_cast<int64_t>(stride) / 2) {
                printf("plane layout does not match YV12 (Y,V,U)\n");
                failures++;
            }
        }
    } else {
        printf("plane layout metadata missing\n");
        failures++;
    }

    void* addr = nullptr;
    ARect region = {0, 0, 0, 0};
    e = mapper->v5.lock(imported, kUsage, region, -1, &addr);
    if (e != AIMAPPER_ERROR_NONE || !addr) {
        printf("mapper lock failed: %d\n", e);
        failures++;
    } else {
        // Touch all three planes at the YV12 offsets and read them back.
        uint8_t* base = static_cast<uint8_t*>(addr);
        const int64_t ySize = static_cast<int64_t>(stride) * kHeight;
        const int64_t cSize = (static_cast<int64_t>(stride) / 2) * (kHeight / 2);
        memset(base, 0x11, static_cast<size_t>(ySize));
        memset(base + ySize, 0x22, static_cast<size_t>(cSize));
        memset(base + ySize + cSize, 0x33, static_cast<size_t>(cSize));
        bool ok = base[0] == 0x11 && base[ySize] == 0x22 && base[ySize + cSize] == 0x33;
        printf("plane write/read %s\n", ok ? "ok" : "FAILED");
        if (!ok) failures++;
        int fence = -1;
        mapper->v5.unlock(imported, &fence);
    }

    mapper->v5.freeBuffer(imported);
    gbAllocator.free(handle);

    printf("%s (%d failure%s)\n", failures ? "FAIL" : "PASS", failures,
           failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
