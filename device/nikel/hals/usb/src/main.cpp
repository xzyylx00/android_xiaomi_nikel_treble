#define LOG_TAG "nikel-usb-service"

#include <android/binder_manager.h>
#include <android/binder_process.h>
#include "Log.h"

#include <memory>

#include "UsbGadgetService.h"
#include "UsbPortService.h"

using aidl::android::hardware::usb::UsbPortService;
using aidl::android::hardware::usb::gadget::UsbGadgetService;

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(8);

    auto port = ndk::SharedRefBase::make<UsbPortService>();
    auto gadget = ndk::SharedRefBase::make<UsbGadgetService>();

    const std::string portName = std::string() + UsbPortService::descriptor + "/default";
    const std::string gadgetName =
            std::string() + UsbGadgetService::descriptor + "/default";

    binder_status_t status =
            AServiceManager_addService(port->asBinder().get(), portName.c_str());
    if (status != STATUS_OK) ALOGE("add %s failed: %d", portName.c_str(), status);

    status = AServiceManager_addService(gadget->asBinder().get(), gadgetName.c_str());
    if (status != STATUS_OK) ALOGE("add %s failed: %d", gadgetName.c_str(), status);

    ALOGI("registered %s and %s", portName.c_str(), gadgetName.c_str());
    ABinderProcess_joinThreadPool();
    return 0;
}
