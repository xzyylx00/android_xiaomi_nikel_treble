/*
 * nikel USB gadget HAL: generic configfs + FunctionFS implementation.
 *
 * The GSI is a vendor-less generic system image.  It expects
 * android.hardware.usb.gadget.IUsbGadget/default to own the configfs gadget.
 * This service implements that interface for the nikel gadget
 * (/config/usb_gadget/g1) and uses FunctionFS for adb/mtp/ptp.
 */
#pragma once

#include <aidl/android/hardware/usb/gadget/BnUsbGadget.h>
#include <aidl/android/hardware/usb/gadget/BnUsbGadgetCallback.h>
#include <aidl/android/hardware/usb/gadget/GadgetFunction.h>
#include <aidl/android/hardware/usb/gadget/IUsbGadget.h>
#include <aidl/android/hardware/usb/gadget/IUsbGadgetCallback.h>
#include <aidl/android/hardware/usb/gadget/Status.h>
#include <aidl/android/hardware/usb/gadget/UsbSpeed.h>

#include <mutex>
#include <string>
#include <vector>

namespace aidl::android::hardware::usb::gadget {

class UsbGadgetService : public BnUsbGadget {
  public:
    UsbGadgetService();

    ndk::ScopedAStatus setCurrentUsbFunctions(
            int64_t functions, const std::shared_ptr<IUsbGadgetCallback>& callback,
            int64_t timeoutMs, int64_t transactionId) override;
    ndk::ScopedAStatus getCurrentUsbFunctions(
            const std::shared_ptr<IUsbGadgetCallback>& callback,
            int64_t transactionId) override;
    ndk::ScopedAStatus getUsbSpeed(const std::shared_ptr<IUsbGadgetCallback>& callback,
                                   int64_t transactionId) override;
    ndk::ScopedAStatus reset(const std::shared_ptr<IUsbGadgetCallback>& callback,
                             int64_t transactionId) override;

  private:
    struct FfsWatch {
        std::string dir;
        std::vector<std::string> endpoints;
    };

    Status tearDown();
    Status setupFunctions(int64_t functions, int64_t timeoutMs,
                          const std::shared_ptr<IUsbGadgetCallback>& callback,
                          int64_t transactionId);
    Status validateAndSetVidPid(int64_t functions);
    bool allEndpointsPresent(const FfsWatch& watch) const;
    void startKeepalive(const std::vector<FfsWatch>& watches, uint64_t generation);
    void stopKeepalive();
    int64_t readCurrentFunctions() const;
    std::string controller() const;

    std::mutex mLock;
    long mCurrentFunctions = 0;
    bool mCurrentFunctionsApplied = false;
    uint64_t mGeneration = 0;
    bool mKeepaliveActive = false;
    std::string mController;
    std::vector<FfsWatch> mWatchList;
};

}  // namespace aidl::android::hardware::usb::gadget
