#define LOG_TAG "nikel-usb-gadget"

#include "UsbGadgetService.h"

#include "Log.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

namespace aidl::android::hardware::usb::gadget {

namespace {

constexpr char kConfig[] = "/config/usb_gadget/g1/configs/b.1";
constexpr char kFunctions[] = "/config/usb_gadget/g1/functions";
constexpr char kUdc[] = "/config/usb_gadget/g1/UDC";
constexpr char kOsDescUse[] = "/config/usb_gadget/g1/os_desc/use";
constexpr char kVendorId[] = "/config/usb_gadget/g1/idVendor";
constexpr char kProductId[] = "/config/usb_gadget/g1/idProduct";
constexpr char kDeviceClass[] = "/config/usb_gadget/g1/bDeviceClass";
constexpr char kDeviceSubClass[] = "/config/usb_gadget/g1/bDeviceSubClass";
constexpr char kDeviceProtocol[] = "/config/usb_gadget/g1/bDeviceProtocol";

std::string readFile(const std::string& path) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    char buf[128];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return {};
    buf[n] = 0;
    std::string out(buf);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' '))
        out.pop_back();
    return out;
}

bool writeFile(const std::string& path, const std::string& value) {
    int fd = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("open %s: %s", path.c_str(), strerror(errno));
        return false;
    }
    ssize_t n = write(fd, value.c_str(), value.size());
    int saved = errno;
    close(fd);
    if (n != (ssize_t)value.size()) {
        ALOGE("write %s='%s': %s", path.c_str(), value.c_str(), strerror(saved));
        return false;
    }
    return true;
}

bool linkFunction(const char* name, int index) {
    std::string target = std::string(kFunctions) + "/" + name;
    std::string link = std::string(kConfig) + "/f" + std::to_string(index);
    unlink(link.c_str());
    if (symlink(target.c_str(), link.c_str()) != 0) {
        ALOGE("symlink %s -> %s: %s", link.c_str(), target.c_str(), strerror(errno));
        return false;
    }
    return true;
}

void removeConfigLinks() {
    DIR* dir = opendir(kConfig);
    if (!dir) return;
    struct dirent* de;
    while ((de = readdir(dir)) != nullptr) {
        if (de->d_name[0] != 'f' || strlen(de->d_name) > 3) continue;
        std::string path = std::string(kConfig) + "/" + de->d_name;
        if (unlink(path.c_str()) != 0 && errno != ENOENT)
            ALOGW("unlink %s: %s", path.c_str(), strerror(errno));
    }
    closedir(dir);
}

std::string prop(const char* name) {
    char buf[PROP_VALUE_MAX] = {};
    if (__system_property_get(name, buf) <= 0) return {};
    return buf;
}

std::string findUdc() {
    std::string ctrl = prop("sys.usb.controller");
    if (!ctrl.empty()) return ctrl;

    DIR* dir = opendir("/sys/class/udc");
    if (!dir) return {};
    std::string out;
    struct dirent* de;
    while ((de = readdir(dir)) != nullptr) {
        if (de->d_name[0] == '.') continue;
        out = de->d_name;
        break;
    }
    closedir(dir);
    return out;
}

bool isFunctionLinked(const char* function) {
    DIR* dir = opendir(kConfig);
    if (!dir) return false;
    bool found = false;
    struct dirent* de;
    while ((de = readdir(dir)) != nullptr) {
        if (de->d_name[0] != 'f') continue;
        std::string path = std::string(kConfig) + "/" + de->d_name;
        char target[256];
        ssize_t n = readlink(path.c_str(), target, sizeof(target) - 1);
        if (n <= 0) continue;
        target[n] = 0;
        if (strstr(target, function) != nullptr) {
            found = true;
            break;
        }
    }
    closedir(dir);
    return found;
}

}  // namespace

UsbGadgetService::UsbGadgetService() : mController(findUdc()) {
    ALOGI("controller=%s", mController.c_str());
    if (mController.empty()) ALOGE("no UDC found; gadget functions may fail");
}

std::string UsbGadgetService::controller() const { return mController; }

Status UsbGadgetService::tearDown() {
    ALOGI("tearDown");
    stopKeepalive();

    /* Pull the gadget down first, then remove the function links. */
    if (!writeFile(kUdc, "none") && !readFile(kUdc).empty())
        ALOGW("could not pull gadget down");
    usleep(100000);

    writeFile(kDeviceClass, "0");
    writeFile(kDeviceSubClass, "0");
    writeFile(kDeviceProtocol, "0");
    writeFile(kOsDescUse, "0");
    removeConfigLinks();
    return Status::SUCCESS;
}

Status UsbGadgetService::validateAndSetVidPid(int64_t functions) {
    std::string pid;
    switch (functions) {
        case GadgetFunction::ADB:
            pid = "0x4ee7";
            break;
        case GadgetFunction::MTP:
            pid = "0x4ee1";
            break;
        case GadgetFunction::ADB | GadgetFunction::MTP:
            pid = "0x4ee2";
            break;
        case GadgetFunction::PTP:
            pid = "0x4ee5";
            break;
        case GadgetFunction::ADB | GadgetFunction::PTP:
            pid = "0x4ee6";
            break;
        default:
            ALOGE("unsupported function combination 0x%llx", (unsigned long long)functions);
            return Status::CONFIGURATION_NOT_SUPPORTED;
    }

    std::string vid = prop("ro.vendor.usb.vid");
    if (vid.empty()) vid = "0x18d1";
    if (!writeFile(kVendorId, vid) || !writeFile(kProductId, pid)) return Status::ERROR;

    writeFile(kDeviceClass, "0");
    writeFile(kDeviceSubClass, "0");
    writeFile(kDeviceProtocol, "0");
    writeFile(kOsDescUse, "1");
    return Status::SUCCESS;
}

bool UsbGadgetService::allEndpointsPresent(const FfsWatch& watch) const {
    for (const auto& ep : watch.endpoints) {
        if (access(ep.c_str(), F_OK) != 0) return false;
    }
    return true;
}

void UsbGadgetService::stopKeepalive() {
    mKeepaliveActive = false;
    ++mGeneration;
}

void UsbGadgetService::startKeepalive(const std::vector<FfsWatch>& watches,
                                      uint64_t generation) {
    mKeepaliveActive = true;
    mWatchList = watches;
    std::thread([this, watches, generation]() {
        ALOGI("keepalive started");
        while (true) {
            usleep(500000);
            std::vector<FfsWatch> current;
            {
                std::lock_guard<std::mutex> lock(mLock);
                if (!mKeepaliveActive || generation != mGeneration) return;
                current = mWatchList;
            }
            bool ready = true;
            for (const auto& watch : current) {
                if (!allEndpointsPresent(watch)) {
                    ready = false;
                    break;
                }
            }
            if (!ready) continue;
            std::string udc = readFile(kUdc);
            if (udc.empty()) {
                ALOGI("keepalive re-binding UDC %s", mController.c_str());
                writeFile(kUdc, mController);
            }
        }
    }).detach();
}

Status UsbGadgetService::setupFunctions(
        int64_t functions, int64_t timeoutMs,
        const std::shared_ptr<IUsbGadgetCallback>& callback, int64_t transactionId) {
    std::vector<FfsWatch> watches;
    int index = 1;
    bool ffs = false;

    if (functions & GadgetFunction::MTP) {
        if (!linkFunction("ffs.mtp", index++)) return Status::ERROR;
        watches.push_back({"/dev/usb-ffs/mtp",
                           {"/dev/usb-ffs/mtp/ep1", "/dev/usb-ffs/mtp/ep2",
                            "/dev/usb-ffs/mtp/ep3"}});
        ffs = true;
    } else if (functions & GadgetFunction::PTP) {
        if (!linkFunction("ffs.ptp", index++)) return Status::ERROR;
        watches.push_back({"/dev/usb-ffs/ptp",
                           {"/dev/usb-ffs/ptp/ep1", "/dev/usb-ffs/ptp/ep2",
                            "/dev/usb-ffs/ptp/ep3"}});
        ffs = true;
    }

    if (functions & GadgetFunction::ADB) {
        if (!linkFunction("ffs.adb", index++)) return Status::ERROR;
        watches.push_back({"/dev/usb-ffs/adb",
                           {"/dev/usb-ffs/adb/ep1", "/dev/usb-ffs/adb/ep2"}});
        ffs = true;
    }

    if (!ffs) {
        /* No FunctionFS function: there is nothing to wait for. */
        if (!writeFile(kUdc, mController)) return Status::ERROR;
        mCurrentFunctionsApplied = true;
        if (callback)
            callback->setCurrentUsbFunctionsCb(functions, Status::SUCCESS, transactionId);
        return Status::SUCCESS;
    }

    /* The framework may invoke the HAL before the userspace daemon writes
     * its FunctionFS descriptors (adb is usually already open; MtpService is
     * started by the USB_STATE broadcast that immediately follows this call).
     * Wait for all endpoints, then pull the gadget up. */
    auto deadline = std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(timeoutMs > 0 ? timeoutMs : 8000);
    bool ready = false;
    while (std::chrono::steady_clock::now() < deadline) {
        ready = true;
        for (const auto& watch : watches) {
            if (!allEndpointsPresent(watch)) {
                ready = false;
                break;
            }
        }
        if (ready) break;
        usleep(50000);
    }

    if (!ready) {
        ALOGE("timed out waiting for FunctionFS endpoints");
        if (callback)
            callback->setCurrentUsbFunctionsCb(functions, Status::ERROR, transactionId);
        return Status::ERROR;
    }

    usleep(100000);
    std::string udc = readFile(kUdc);
    if (udc.empty()) {
        if (!writeFile(kUdc, mController)) {
            if (callback)
                callback->setCurrentUsbFunctionsCb(functions, Status::ERROR, transactionId);
            return Status::ERROR;
        }
    }

    mCurrentFunctionsApplied = true;
    startKeepalive(watches, mGeneration);
    if (callback)
        callback->setCurrentUsbFunctionsCb(functions, Status::SUCCESS, transactionId);
    return Status::SUCCESS;
}

ndk::ScopedAStatus UsbGadgetService::setCurrentUsbFunctions(
        int64_t functions, const std::shared_ptr<IUsbGadgetCallback>& callback,
        int64_t timeoutMs, int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    ALOGI("setCurrentUsbFunctions(0x%llx, timeout=%lld)",
          (unsigned long long)functions, (long long)timeoutMs);

    /* Avoid re-enumerating the host when the framework re-applies the
     * configuration that is already linked and bound (common at boot and
     * after adbd restarts). */
    if (functions != GadgetFunction::NONE && functions == readCurrentFunctions() &&
        !readFile(kUdc).empty()) {
        ALOGI("functions already applied; no-op");
        mCurrentFunctions = functions;
        mCurrentFunctionsApplied = true;
        if (callback)
            callback->setCurrentUsbFunctionsCb(functions, Status::SUCCESS, transactionId);
        return ndk::ScopedAStatus::ok();
    }

    mCurrentFunctions = functions;
    mCurrentFunctionsApplied = false;

    Status status = tearDown();
    if (status != Status::SUCCESS) {
        if (callback)
            callback->setCurrentUsbFunctionsCb(functions, status, transactionId);
        return ndk::ScopedAStatus::ok();
    }

    usleep(100000);

    if (functions == GadgetFunction::NONE) {
        if (callback)
            callback->setCurrentUsbFunctionsCb(functions, Status::SUCCESS, transactionId);
        return ndk::ScopedAStatus::ok();
    }

    status = validateAndSetVidPid(functions);
    if (status != Status::SUCCESS) {
        if (callback)
            callback->setCurrentUsbFunctionsCb(functions, status, transactionId);
        return ndk::ScopedAStatus::ok();
    }

    status = setupFunctions(functions, timeoutMs, callback, transactionId);
    if (status != Status::SUCCESS) {
        /* setupFunctions already called the callback on failure. */
        return ndk::ScopedAStatus::ok();
    }

    return ndk::ScopedAStatus::ok();
}

int64_t UsbGadgetService::readCurrentFunctions() const {
    int64_t functions = 0;
    if (isFunctionLinked("ffs.adb")) functions |= GadgetFunction::ADB;
    if (isFunctionLinked("ffs.mtp")) functions |= GadgetFunction::MTP;
    if (isFunctionLinked("ffs.ptp")) functions |= GadgetFunction::PTP;
    return functions;
}

ndk::ScopedAStatus UsbGadgetService::getCurrentUsbFunctions(
        const std::shared_ptr<IUsbGadgetCallback>& callback, int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    int64_t functions = readCurrentFunctions();
    mCurrentFunctions = functions;
    mCurrentFunctionsApplied = !readFile(kUdc).empty();
    ALOGI("getCurrentUsbFunctions -> 0x%llx applied=%d", (unsigned long long)functions,
          mCurrentFunctionsApplied);
    if (callback)
        callback->getCurrentUsbFunctionsCb(
                functions,
                mCurrentFunctionsApplied ? Status::FUNCTIONS_APPLIED
                                         : Status::FUNCTIONS_NOT_APPLIED,
                transactionId);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbGadgetService::getUsbSpeed(
        const std::shared_ptr<IUsbGadgetCallback>& callback, int64_t transactionId) {
    std::string ctrl = mController.empty() ? findUdc() : mController;
    std::string speed = readFile("/sys/class/udc/" + ctrl + "/current_speed");
    UsbSpeed out = UsbSpeed::UNKNOWN;
    if (speed == "low-speed")
        out = UsbSpeed::LOWSPEED;
    else if (speed == "full-speed")
        out = UsbSpeed::FULLSPEED;
    else if (speed == "high-speed")
        out = UsbSpeed::HIGHSPEED;
    else if (speed == "super-speed")
        out = UsbSpeed::SUPERSPEED;
    else if (speed == "super-speed-plus")
        out = UsbSpeed::SUPERSPEED_10Gb;

    ALOGI("getUsbSpeed: %s -> %d", speed.c_str(), (int)out);
    if (callback) callback->getUsbSpeedCb(out, transactionId);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbGadgetService::reset(
        const std::shared_ptr<IUsbGadgetCallback>& callback, int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    ALOGI("reset");
    writeFile(kUdc, "none");
    usleep(150000);
    bool ok = writeFile(kUdc, mController);
    if (callback) callback->resetCb(ok ? Status::SUCCESS : Status::ERROR, transactionId);
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::usb::gadget
