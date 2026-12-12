#define LOG_TAG "nikel-usb-port"

#include "UsbPortService.h"

#include "Log.h"

namespace aidl::android::hardware::usb {

PortStatus UsbPortService::makePortStatus() const {
    PortStatus status;
    status.portName = kPortName;
    status.currentDataRole = PortDataRole::DEVICE;
    status.currentPowerRole = PortPowerRole::SINK;
    status.currentMode = PortMode::UFP;
    status.canChangeMode = false;
    status.canChangeDataRole = false;
    status.canChangePowerRole = false;
    status.supportedModes = {PortMode::UFP};
    status.supportedContaminantProtectionModes = {};
    status.supportsEnableContaminantPresenceProtection = false;
    status.contaminantProtectionStatus = ContaminantProtectionStatus::NONE;
    status.supportsEnableContaminantPresenceDetection = false;
    status.contaminantDetectionStatus = ContaminantDetectionStatus::NOT_SUPPORTED;
    status.usbDataStatus = {UsbDataStatus::ENABLED};
    status.powerTransferLimited = false;
    status.powerBrickStatus = PowerBrickStatus::UNKNOWN;
    status.supportsComplianceWarnings = false;
    status.complianceWarnings = {};
    status.plugOrientation = PlugOrientation::UNKNOWN;
    status.supportedAltModes = {};
    return status;
}

ndk::ScopedAStatus UsbPortService::enableContaminantPresenceDetection(
        const std::string& portName, bool enable, int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mCallback)
        mCallback->notifyContaminantEnabledStatus(portName, enable, Status::NOT_SUPPORTED,
                                                  transactionId);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbPortService::enableUsbData(const std::string& portName, bool enable,
                                                 int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mCallback) {
        auto ret = mCallback->notifyEnableUsbDataStatus(portName, enable, Status::SUCCESS,
                                                        transactionId);
        if (!ret.isOk()) ALOGW("notifyEnableUsbDataStatus: %s", ret.getDescription().c_str());
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbPortService::enableUsbDataWhileDocked(const std::string& portName,
                                                            int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mCallback)
        mCallback->notifyEnableUsbDataWhileDockedStatus(portName, Status::NOT_SUPPORTED,
                                                        transactionId);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbPortService::queryPortStatus(int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    ALOGI("queryPortStatus tid=%lld (1 UFP/device port)", (long long)transactionId);
    if (mCallback) {
        std::vector<PortStatus> ports{makePortStatus()};
        mCallback->notifyPortStatusChange(ports, Status::SUCCESS);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbPortService::setCallback(
        const std::shared_ptr<IUsbCallback>& callback) {
    std::lock_guard<std::mutex> lock(mLock);
    ALOGI("setCallback %p", callback.get());
    mCallback = callback;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbPortService::switchRole(const std::string& portName,
                                              const PortRole& role,
                                              int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    bool device = false;
    bool sink = false;
    switch (role.getTag()) {
        case PortRole::dataRole:
            device = role.get<PortRole::dataRole>() == PortDataRole::DEVICE;
            sink = true;
            break;
        case PortRole::powerRole:
            sink = role.get<PortRole::powerRole>() == PortPowerRole::SINK;
            device = true;
            break;
        case PortRole::mode:
            device = role.get<PortRole::mode>() == PortMode::UFP;
            sink = device;
            break;
        default:
            break;
    }
    Status status = (device && sink) ? Status::SUCCESS : Status::NOT_SUPPORTED;
    if (mCallback) mCallback->notifyRoleSwitchStatus(portName, role, status, transactionId);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbPortService::limitPowerTransfer(const std::string& portName,
                                                      bool limit,
                                                      int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mCallback)
        mCallback->notifyLimitPowerTransferStatus(portName, limit, Status::NOT_SUPPORTED,
                                                  transactionId);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus UsbPortService::resetUsbPort(const std::string& portName,
                                                int64_t transactionId) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mCallback)
        mCallback->notifyResetUsbPortStatus(portName, Status::NOT_SUPPORTED, transactionId);
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::usb
