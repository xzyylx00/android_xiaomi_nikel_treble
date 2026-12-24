#include "CameraDevice.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <vector>

#include <system/camera_metadata.h>

#include <aidl/android/hardware/camera/common/Status.h>
#include <aidl/android/hardware/camera/common/TorchModeStatus.h>
#include <android/binder_auto_utils.h>

#include "Log.h"

namespace nikel {
namespace camera_torch {
namespace {

constexpr char kCameraId[] = "device@1.1/internal/0";
constexpr char kFlashlightBrightness[] = "/sys/class/leds/flashlight/brightness";
constexpr const char* kTorchBrightnessCandidates[] = {
        "/sys/class/leds/flashlight/brightness",
        "/sys/class/leds/white:flash/brightness",
        "/sys/class/leds/yellow:flash/brightness",
};

static std::string findTorchBrightness() {
    for (const char* path : kTorchBrightnessCandidates) {
        if (access(path, F_OK) == 0)
            return path;
    }
    DIR* dir = opendir("/sys/class/leds");
    if (dir) {
        std::string best;
        std::string listed;
        struct dirent* ent;
        while ((ent = readdir(dir)) != nullptr) {
            if (ent->d_name[0] == '.')
                continue;
            if (!listed.empty())
                listed += ",";
            listed += ent->d_name;
            std::string candidate = std::string("/sys/class/leds/") + ent->d_name +
                                    "/brightness";
            if (access(candidate.c_str(), F_OK) != 0)
                continue;
            const std::string name(ent->d_name);
            /* Never touch button-backlight or other LEDs: only the
             * LM3643 flash-class devices (white:flash/yellow:flash) or an
             * explicitly named flashlight node are valid torch targets. */
            if (name == "flashlight" || name.find("flash") != std::string::npos) {
                if (best.empty() || name == "flashlight")
                    best = candidate;
            }
        }
        closedir(dir);
        ALOGI("torch camera: LED entries=%s selected=%s", listed.c_str(),
              best.empty() ? "(none)" : best.c_str());
        if (!best.empty())
            return best;
    }
    return kFlashlightBrightness;
}

using aidl::android::hardware::camera::common::Status;
using aidl::android::hardware::camera::common::TorchModeStatus;

ndk::ScopedAStatus statusError(Status status) {
    return ndk::ScopedAStatus::fromServiceSpecificError(static_cast<int32_t>(status));
}

bool addU8(camera_metadata_t* metadata, uint32_t tag, uint8_t value) {
    return add_camera_metadata_entry(metadata, tag, &value, 1) == 0;
}

bool addI32(camera_metadata_t* metadata, uint32_t tag, int32_t value) {
    return add_camera_metadata_entry(metadata, tag, &value, 1) == 0;
}

}  // namespace

CameraDevice::CameraDevice(std::shared_ptr<ProviderState> state) : mState(std::move(state)) {}

ndk::ScopedAStatus CameraDevice::getCameraCharacteristics(
        aidl::android::hardware::camera::device::CameraMetadata* metadata) {
    // This is deliberately a very small but structurally valid camera_metadata
    // buffer.  CameraService validates the structure; the Java camera2 layer
    // only needs FLASH_INFO_AVAILABLE and LENS_FACING for the torch tile.
    camera_metadata_t* raw = allocate_camera_metadata(16, 512);
    if (raw == nullptr) {
        ALOGE("torch camera: allocate_camera_metadata failed");
        return statusError(Status::INTERNAL_ERROR);
    }

    bool ok = true;
    ok &= addU8(raw, ANDROID_FLASH_INFO_AVAILABLE, ANDROID_FLASH_INFO_AVAILABLE_TRUE);
    ok &= addI32(raw, ANDROID_FLASH_INFO_STRENGTH_DEFAULT_LEVEL, 1);
    ok &= addI32(raw, ANDROID_FLASH_INFO_STRENGTH_MAXIMUM_LEVEL, 1);
    ok &= addU8(raw, ANDROID_LENS_FACING, ANDROID_LENS_FACING_BACK);
    ok &= addU8(raw, ANDROID_INFO_SUPPORTED_HARDWARE_LEVEL,
                ANDROID_INFO_SUPPORTED_HARDWARE_LEVEL_LIMITED);
    ok &= addI32(raw, ANDROID_SENSOR_ORIENTATION, 0);

    const uint8_t capabilities[] = {
            ANDROID_REQUEST_AVAILABLE_CAPABILITIES_BACKWARD_COMPATIBLE,
    };
    ok &= add_camera_metadata_entry(raw, ANDROID_REQUEST_AVAILABLE_CAPABILITIES, capabilities,
                                    sizeof(capabilities)) == 0;

    if (!ok || sort_camera_metadata(raw) != 0) {
        ALOGE("torch camera: failed to build camera characteristics");
        free_camera_metadata(raw);
        return statusError(Status::INTERNAL_ERROR);
    }

    const size_t size = get_camera_metadata_compact_size(raw);
    metadata->metadata.resize(size);
    if (copy_camera_metadata(metadata->metadata.data(), size, raw) == nullptr) {
        ALOGE("torch camera: failed to copy camera characteristics");
        free_camera_metadata(raw);
        metadata->metadata.clear();
        return statusError(Status::INTERNAL_ERROR);
    }
    free_camera_metadata(raw);

    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus CameraDevice::getPhysicalCameraCharacteristics(
        const std::string& /*physicalCameraId*/,
        aidl::android::hardware::camera::device::CameraMetadata* /*metadata*/) {
    return statusError(Status::ILLEGAL_ARGUMENT);
}

ndk::ScopedAStatus CameraDevice::getResourceCost(
        aidl::android::hardware::camera::common::CameraResourceCost* cost) {
    cost->resourceCost = 100;
    cost->conflictingDevices.clear();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus CameraDevice::isStreamCombinationSupported(
        const aidl::android::hardware::camera::device::StreamConfiguration& /*streams*/,
        bool* support) {
    *support = false;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus CameraDevice::open(
        const std::shared_ptr<
                aidl::android::hardware::camera::device::ICameraDeviceCallback>& /*callback*/,
        std::shared_ptr<aidl::android::hardware::camera::device::ICameraDeviceSession>* session) {
    if (session != nullptr) {
        session->reset();
    }
    return statusError(Status::OPERATION_NOT_SUPPORTED);
}

ndk::ScopedAStatus CameraDevice::openInjectionSession(
        const std::shared_ptr<
                aidl::android::hardware::camera::device::ICameraDeviceCallback>& /*callback*/,
        std::shared_ptr<aidl::android::hardware::camera::device::ICameraInjectionSession>*
                session) {
    if (session != nullptr) {
        session->reset();
    }
    return statusError(Status::OPERATION_NOT_SUPPORTED);
}

ndk::ScopedAStatus CameraDevice::setTorchMode(bool on) {
    std::lock_guard<std::mutex> guard(mTorchLock);

    const std::string brightness_path = findTorchBrightness();
    const int fd = ::open(brightness_path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("torch camera: cannot open %s: %s", brightness_path.c_str(), strerror(errno));
        auto callback = mState->getCallback();
        if (callback) {
            callback->torchModeStatusChange(kCameraId, TorchModeStatus::NOT_AVAILABLE);
        }
        return statusError(Status::INTERNAL_ERROR);
    }

    char value[16];
    if (on) {
        int max_brightness = 255;
        char max_path[256];
        snprintf(max_path, sizeof(max_path), "%s", brightness_path.c_str());
        char* slash = strrchr(max_path, '/');
        if (slash) {
            snprintf(slash + 1, sizeof(max_path) - (slash + 1 - max_path), "max_brightness");
        }
        const int max_fd = ::open(max_path, O_RDONLY | O_CLOEXEC);
        if (max_fd >= 0) {
            char buf[16];
            const ssize_t n = read(max_fd, buf, sizeof(buf) - 1);
            close(max_fd);
            if (n > 0) {
                buf[n] = '\0';
                const int parsed = atoi(buf);
                if (parsed > 0 && parsed <= 255)
                    max_brightness = parsed;
            }
        }
        snprintf(value, sizeof(value), "%d", max_brightness);
    } else {
        snprintf(value, sizeof(value), "0");
    }
    const size_t length = strlen(value);
    const ssize_t written = write(fd, value, length);
    const int savedErrno = errno;
    close(fd);

    if (written != static_cast<ssize_t>(length)) {
        ALOGE("torch camera: write %s to %s failed: %s", value, brightness_path.c_str(),
              strerror(savedErrno));
        return statusError(Status::INTERNAL_ERROR);
    }

    mTorchOn = on;

    // CameraService updates its torch-status map only from this callback.
    auto callback = mState->getCallback();
    if (callback) {
        const auto status = callback->torchModeStatusChange(
                kCameraId, on ? TorchModeStatus::AVAILABLE_ON : TorchModeStatus::AVAILABLE_OFF);
        if (!status.isOk()) {
            ALOGW("torch camera: torchModeStatusChange(%d) failed: %s", on,
                  status.getMessage());
        }
    } else {
        ALOGW("torch camera: no provider callback for torch status");
    }

    ALOGI("torch camera: torch %s", on ? "on" : "off");
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus CameraDevice::turnOnTorchWithStrengthLevel(int32_t strength) {
    if (strength < 0) {
        return statusError(Status::ILLEGAL_ARGUMENT);
    }
    return setTorchMode(strength > 0);
}

ndk::ScopedAStatus CameraDevice::getTorchStrengthLevel(int32_t* strength) {
    if (strength == nullptr) {
        return statusError(Status::ILLEGAL_ARGUMENT);
    }
    *strength = mTorchOn ? 1 : 0;
    return ndk::ScopedAStatus::ok();
}

}  // namespace camera_torch
}  // namespace nikel
