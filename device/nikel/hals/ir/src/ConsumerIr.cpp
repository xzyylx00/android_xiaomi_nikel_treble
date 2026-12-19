/*
 * nikel consumer IR HAL - /dev/irtx backend.
 *
 * ABI of nikel_irtx.ko (same as the stock mt6797 irtx driver):
 *   open("/dev/irtx", O_RDWR)               exclusive
 *   ioctl(0x40045200, &u32 hz)              carrier frequency
 *   ioctl(0x4004520a, &u32 enable)          LED enable (accepted, no-op)
 *   write(fd, &u32[], bytes)                alternating mark/space, us
 *
 * The kernel requires an even number of entries (2..1024), so an odd AIDL
 * pattern gets a trailing 0-length space: the driver already forces the pad
 * off when write() completes, so this is invisible on the wire.
 */
#include "ConsumerIr.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <android/log.h>

#include <cinttypes>
#include <cstdint>
#include <cstring>
#include <vector>

#define LOG_TAG "nikel-ir"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

namespace nikel {
namespace ir {

namespace {

constexpr char kDevice[] = "/dev/irtx";

// Must match the driver and the range advertised by getCarrierFreqs().
constexpr int32_t kMinHz = 30000;
constexpr int32_t kMaxHz = 56000;
constexpr size_t kMaxEntries = 1024;
constexpr int64_t kMaxTotalUs = 2000000;  // 2 s, same as the driver

// Stock uapi/linux/irtx.h ioctl numbers.
constexpr unsigned int kIocSetCarrierFreq = _IOW('R', 0, unsigned int);
constexpr unsigned int kIocSetLedEnable = _IOW('R', 10, unsigned int);

}  // namespace

ConsumerIr::~ConsumerIr() {
    std::lock_guard<std::mutex> guard(lock_);
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
}

int ConsumerIr::EnsureOpenLocked() {
    if (fd_ >= 0) {
        return 0;
    }

    int fd = open(kDevice, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        int saved = errno;
        LOGE("open(%s) failed: %s", kDevice, strerror(saved));
        return -saved;
    }

    // Accepted by the driver for ABI compatibility; the pad is never left
    // statically on, only carrier bursts emit.
    unsigned int enable = 1;
    if (ioctl(fd, kIocSetLedEnable, &enable) < 0) {
        LOGW("IRTX_IOC_SET_IRTX_LED_EN failed: %s", strerror(errno));
    }

    fd_ = fd;
    carrierHz_ = 38000;  // driver default after open()
    LOGI("opened %s", kDevice);
    return 0;
}

::ndk::ScopedAStatus ConsumerIr::getCarrierFreqs(
    std::vector<aidl::android::hardware::ir::ConsumerIrFreqRange>* out) {
    aidl::android::hardware::ir::ConsumerIrFreqRange range;

    range.minHz = kMinHz;
    range.maxHz = kMaxHz;
    out->clear();
    out->push_back(range);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus ConsumerIr::transmit(int32_t carrierFreqHz,
                                         const std::vector<int32_t>& pattern) {
    if (carrierFreqHz < kMinHz || carrierFreqHz > kMaxHz) {
        LOGE("unsupported carrier %d Hz (supported %d..%d)", carrierFreqHz, kMinHz,
             kMaxHz);
        return ::ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    if (pattern.empty()) {
        LOGE("empty pattern");
        return ::ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    if (pattern.size() > kMaxEntries) {
        LOGE("pattern too long (%zu entries, max %zu)", pattern.size(), kMaxEntries);
        return ::ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    int64_t totalUs = 0;
    for (int32_t durationUs : pattern) {
        if (durationUs < 0) {
            LOGE("negative duration %d us", durationUs);
            return ::ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        totalUs += durationUs;
        if (totalUs > kMaxTotalUs) {
            LOGE("pattern total %" PRId64 " us exceeds %" PRId64 " us", totalUs,
                 kMaxTotalUs);
            return ::ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
    }

    std::lock_guard<std::mutex> guard(lock_);

    int ret = EnsureOpenLocked();
    if (ret < 0) {
        return ::ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
    }

    if (carrierFreqHz != carrierHz_) {
        unsigned int hz = static_cast<unsigned int>(carrierFreqHz);
        if (ioctl(fd_, kIocSetCarrierFreq, &hz) < 0) {
            LOGE("IRTX_IOC_SET_CARRIER_FREQ(%u) failed: %s", hz, strerror(errno));
            carrierHz_ = 0;
            return ::ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
        }
        carrierHz_ = carrierFreqHz;
    }

    std::vector<uint32_t> buf;
    buf.reserve(pattern.size() + 1);
    for (int32_t durationUs : pattern) {
        buf.push_back(static_cast<uint32_t>(durationUs));
    }
    if ((buf.size() & 1) != 0) {
        buf.push_back(0);
    }

    ssize_t wrote = write(fd_, buf.data(), buf.size() * sizeof(uint32_t));
    if (wrote != static_cast<ssize_t>(buf.size() * sizeof(uint32_t))) {
        LOGE("write(%zu entries) failed: %s", buf.size(),
             wrote < 0 ? strerror(errno) : "short write");
        return ::ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
    }

    return ::ndk::ScopedAStatus::ok();
}

}  // namespace ir
}  // namespace nikel
