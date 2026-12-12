/*
 * Minimal android.hardware.usb.IUsb/default for the nikel port.
 *
 * The device has no Type-C/PD controller and no USB port-manager hardware.
 * The framework still requires an IUsb instance: UsbService constructs
 * UsbPortManager unconditionally when UsbHostManager is present and
 * UsbPortManager's AIDL backend waits for this service.  We report one
 * virtual micro-USB device-mode port so Settings' USB default screen can
 * enable the function choices; there is no Type-C/PD role switch hardware.
 */
#pragma once

#include <aidl/android/hardware/usb/BnUsb.h>
#include <aidl/android/hardware/usb/BnUsbCallback.h>
#include <aidl/android/hardware/usb/IUsb.h>
#include <aidl/android/hardware/usb/IUsbCallback.h>
#include <aidl/android/hardware/usb/ContaminantDetectionStatus.h>
#include <aidl/android/hardware/usb/ContaminantProtectionStatus.h>
#include <aidl/android/hardware/usb/PlugOrientation.h>
#include <aidl/android/hardware/usb/PortRole.h>
#include <aidl/android/hardware/usb/PowerBrickStatus.h>
#include <aidl/android/hardware/usb/PortDataRole.h>
#include <aidl/android/hardware/usb/PortMode.h>
#include <aidl/android/hardware/usb/PortPowerRole.h>
#include <aidl/android/hardware/usb/PortStatus.h>
#include <aidl/android/hardware/usb/UsbDataStatus.h>
#include <aidl/android/hardware/usb/Status.h>

#include <mutex>
#include <string>
#include <vector>

namespace aidl::android::hardware::usb {

class UsbPortService : public BnUsb {
  public:
    ndk::ScopedAStatus enableContaminantPresenceDetection(
            const std::string& portName, bool enable, int64_t transactionId) override;
    ndk::ScopedAStatus enableUsbData(const std::string& portName, bool enable,
                                     int64_t transactionId) override;
    ndk::ScopedAStatus enableUsbDataWhileDocked(const std::string& portName,
                                                int64_t transactionId) override;
    ndk::ScopedAStatus queryPortStatus(int64_t transactionId) override;
    ndk::ScopedAStatus setCallback(const std::shared_ptr<IUsbCallback>& callback) override;
    ndk::ScopedAStatus switchRole(const std::string& portName, const PortRole& role,
                                  int64_t transactionId) override;
    ndk::ScopedAStatus limitPowerTransfer(const std::string& portName, bool limit,
                                          int64_t transactionId) override;
    ndk::ScopedAStatus resetUsbPort(const std::string& portName,
                                    int64_t transactionId) override;

  private:
    PortStatus makePortStatus() const;
    static constexpr const char* kPortName = "port0";
    std::mutex mLock;
    std::shared_ptr<IUsbCallback> mCallback;
};

}  // namespace aidl::android::hardware::usb
