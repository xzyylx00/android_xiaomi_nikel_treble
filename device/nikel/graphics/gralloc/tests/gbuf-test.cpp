/*
 * gbuf-test: allocate through libui's GraphicBufferAllocator (allocator HAL
 * V2 + mapper.nikel.so), then map it through the mapper V5 stable-C API.
 *
 * 1080x1920 RGBA_8888, write a pattern, unlock, lock again, verify.
 */

#include "gbuf_shim.h"

#include <android/hardware/graphics/mapper/IMapper.h>

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr uint32_t kWidth = 1080;
constexpr uint32_t kHeight = 1920;

constexpr uint64_t kUsage = 0x00000003u /* SW_READ_OFTEN */ | 0x00000030u /* SW_WRITE_OFTEN */ |
                            0x00000200u /* HW_RENDER */;

uint32_t patternAt(uint32_t x, uint32_t y) {
    return 0xff000000u | ((x & 0xff) << 16) | ((y & 0xff) << 8) | ((x ^ y) & 0xff);
}

AIMapper* loadMapper() {
    void* so = dlopen("/vendor/lib64/hw/mapper.nikel.so", RTLD_NOW | RTLD_LOCAL);
    if (!so) {
        fprintf(stderr, "dlopen mapper.nikel.so failed: %s\n", dlerror());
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

}  // namespace

int main(int argc, char **argv) {
    const bool yuv = argc > 1 && strcmp(argv[1], "yuv") == 0;
    const uint32_t format = yuv ? android::PIXEL_FORMAT_YCbCr_420_888
                                : android::PIXEL_FORMAT_RGBA_8888;
    const uint64_t usage = yuv ? (0x00000003u | 0x00000030u | 0x00020000u) : kUsage;
    android::GraphicBufferAllocator& allocator = android::GraphicBufferAllocator::get();

    buffer_handle_t handle = nullptr;
    uint32_t stride = 0;
    android::status_t err = allocator.allocate(kWidth, kHeight, format,
                                               /*layerCount=*/1, usage, &handle, &stride,
                                               "gbuf-test");
    if (err != 0 || handle == nullptr) {
        fprintf(stderr, "GraphicBufferAllocator::allocate failed: %d (%s)\n", err, strerror(-err));
        return 1;
    }
    printf("allocated handle=%p numFds=%d numInts=%d stride=%u\n", static_cast<const void*>(handle),
           handle->numFds, handle->numInts, stride);
    printf("handle data[0]=%d ints:", handle->data[0]);
    for (int i = 0; i < handle->numInts; i++) printf(" %d", handle->data[handle->numFds + i]);
    printf("\n");

    // Exercise libui's own mapper loader (VINTF check + dlopen).
    android::GraphicBufferMapper::preloadHal();

    AIMapper* mapper = loadMapper();
    if (!mapper) {
        allocator.free(handle);
        return 1;
    }

    buffer_handle_t imported = nullptr;
    AIMapper_Error e = mapper->v5.importBuffer(handle, &imported);
    if (e != AIMAPPER_ERROR_NONE || !imported) {
        fprintf(stderr, "mapper importBuffer failed: %d\n", e);
        allocator.free(handle);
        return 1;
    }

    uint32_t numFds = 0, numInts = 0;
    mapper->v5.getTransportSize(imported, &numFds, &numInts);
    printf("mapper transport size: numFds=%u numInts=%u\n", numFds, numInts);

    void* addr = nullptr;
    ARect region = {0, 0, 0, 0};
    e = mapper->v5.lock(imported, 0x00000003u | 0x00000030u, region, -1, &addr);
    if (e != AIMAPPER_ERROR_NONE || !addr) {
        fprintf(stderr, "mapper lock failed: %d\n", e);
        mapper->v5.freeBuffer(imported);
        allocator.free(handle);
        return 1;
    }
    printf("locked addr=%p\n", addr);
    if (yuv) {
        printf("YUV allocate/import/lock PASS\n");
        int rel = -1;
        mapper->v5.unlock(imported, &rel);
        mapper->v5.freeBuffer(imported);
        allocator.free(handle);
        return 0;
    }

    for (uint32_t y = 0; y < kHeight; y++) {
        uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(addr) +
                                                    static_cast<size_t>(y) * stride * 4);
        for (uint32_t x = 0; x < kWidth; x++) row[x] = patternAt(x, y);
    }
    mapper->v5.flushLockedBuffer(imported);

    int releaseFence = -1;
    e = mapper->v5.unlock(imported, &releaseFence);
    if (e != AIMAPPER_ERROR_NONE) {
        fprintf(stderr, "mapper unlock failed: %d\n", e);
        mapper->v5.freeBuffer(imported);
        allocator.free(handle);
        return 1;
    }

    addr = nullptr;
    e = mapper->v5.lock(imported, 0x00000003u, region, -1, &addr);
    if (e != AIMAPPER_ERROR_NONE || !addr) {
        fprintf(stderr, "second lock failed: %d\n", e);
        mapper->v5.freeBuffer(imported);
        allocator.free(handle);
        return 1;
    }
    int bad = 0;
    for (uint32_t y = 0; y < kHeight && bad < 8; y += 37) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(addr) + static_cast<size_t>(y) * stride * 4);
        for (uint32_t x = 0; x < kWidth; x += 53) {
            uint32_t want = patternAt(x, y);
            if (row[x] != want) {
                fprintf(stderr, "mismatch at %u,%u: got 0x%08x want 0x%08x\n", x, y, row[x], want);
                bad++;
            }
        }
    }
    mapper->v5.unlock(imported, &releaseFence);

    // Metadata queries through the standard metadata API.  get*() returns the
    // encoded byte count; the payload is: int64 nameLen, name bytes, value.
    constexpr const char* kStd = "android.hardware.graphics.common.StandardMetadataType";
    uint8_t mbuf[256];
    auto getEncoded = [&](int64_t type, int32_t* outLen) -> const uint8_t* {
        AIMapper_MetadataType mt{kStd, type};
        int32_t n = mapper->v5.getMetadata(imported, mt, mbuf, sizeof(mbuf));
        if (n < 16 || n > static_cast<int32_t>(sizeof(mbuf))) return nullptr;
        *outLen = n;
        return mbuf;
    };
    auto getU64 = [&](int64_t type, uint64_t* out) {
        int32_t n = 0;
        const uint8_t* p = getEncoded(type, &n);
        if (!p) return false;
        int64_t nameLen = 0;
        memcpy(&nameLen, p, 8);
        // header = name string + int64 header value (the type id), then data
        if (nameLen < 0 || 8 + nameLen + 8 + 8 > n) return false;
        memcpy(out, p + 8 + nameLen + 8, 8);
        return true;
    };
    auto getU32 = [&](int64_t type, uint32_t* out) {
        int32_t n = 0;
        const uint8_t* p = getEncoded(type, &n);
        if (!p) return false;
        int64_t nameLen = 0;
        memcpy(&nameLen, p, 8);
        if (nameLen < 0 || 8 + nameLen + 8 + 4 > n) return false;
        memcpy(out, p + 8 + nameLen + 8, 4);
        return true;
    };
    uint64_t w = 0, h = 0, layers = 0, modifier = 0, allocSize = 0;
    uint32_t fourcc = 0, strideMeta = 0;
    bool metaOk = getU64(3 /* WIDTH */, &w) && getU64(4 /* HEIGHT */, &h) &&
                  getU64(5 /* LAYER_COUNT */, &layers) &&
                  getU32(7 /* PIXEL_FORMAT_FOURCC */, &fourcc) &&
                  getU64(8 /* PIXEL_FORMAT_MODIFIER */, &modifier) &&
                  getU64(10 /* ALLOCATION_SIZE */, &allocSize) &&
                  getU32(23 /* STRIDE */, &strideMeta);
    printf("metadata: width=%llu height=%llu layers=%llu stride=%u fourcc=0x%llx modifier=0x%llx "
           "size=%llu\n",
           (unsigned long long)w, (unsigned long long)h, (unsigned long long)layers, strideMeta,
           (unsigned long long)fourcc, (unsigned long long)modifier,
           (unsigned long long)allocSize);

    mapper->v5.freeBuffer(imported);
    allocator.free(handle);

    if (bad) {
        fprintf(stderr, "FAIL: %d mismatches\n", bad);
        return 1;
    }
    if (!metaOk || w != kWidth || h != kHeight || layers != 1 || strideMeta != stride) {
        fprintf(stderr, "FAIL: metadata mismatch (ok=%d w=%llu h=%llu layers=%llu stride=%u)\n",
                metaOk, (unsigned long long)w, (unsigned long long)h,
                (unsigned long long)layers, strideMeta);
        return 1;
    }
    printf("PASS\n");
    return 0;
}
