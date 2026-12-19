/*
 * nikel consumer IR HAL - service entry point.
 *
 * Registers android.hardware.ir.IConsumerIr/default (AIDL v1).  The
 * production binary is compiled with VINTF stability and must be declared in
 * the device manifest; init starts it at boot.  See README.md for the runtime
 * test binary.
 */
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <android/binder_status.h>
#include <android/log.h>

#include <unistd.h>

#include <string>

#include "ConsumerIr.h"

#define LOG_TAG "nikel-ir"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

using aidl::android::hardware::ir::IConsumerIr;

int main() {
    LOGI("starting IConsumerIr v%d (pid=%d)", IConsumerIr::version, getpid());

    auto ir = ndk::SharedRefBase::make<nikel::ir::ConsumerIr>();
    if (ir == nullptr) {
        LOGE("failed to allocate ConsumerIr implementation");
        return 1;
    }

    const std::string instance = std::string(IConsumerIr::descriptor) + "/default";
    ndk::SpAIBinder binder = ir->asBinder();
    binder_exception_t status = AServiceManager_addService(binder.get(), instance.c_str());
    if (status != EX_NONE) {
        LOGE("AServiceManager_addService(%s) failed: %d", instance.c_str(), status);
        LOGE("a vintf-stable AIDL service must be declared in the device manifest "
             "before servicemanager starts; use the -runtime binary for an "
             "unrebooted device");
        return 1;
    }
    LOGI("registered %s", instance.c_str());

    // Transmits are serialized by the mutex in ConsumerIr; a small pool is
    // enough for one blocking call plus getCarrierFreqs().
    ABinderProcess_setThreadPoolMaxThreadCount(2);
    ABinderProcess_startThreadPool();
    ABinderProcess_joinThreadPool();

    LOGE("binder thread pool exited unexpectedly");
    return 1;
}
