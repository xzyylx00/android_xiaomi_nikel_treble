// Minimal 32-bit Android 15 OMX HAL service (same job as
// frameworks/av/services/mediacodec/main_codecservice.cpp, minus minijail).
// Registers IOmx + IOmxStore as "default" on /dev/hwbinder, which is what
// MediaCodecList/OmxInfoBuilder look up on Android 15.  (/dev/vndbinder is
// the vendor *binder* node; HIDL services must live on hwbinder, and the
// VINTF manifest advertises <transport>hwbinder</transport>.)
//
// Build with NDK r27c against the GSI's 32-bit libstagefright_omx.so.

#include <binder/ProcessState.h>
#include <hidl/HidlTransportSupport.h>
#include <media/stagefright/omx/1.0/Omx.h>
#include <media/stagefright/omx/1.0/OmxStore.h>

#include <cstdio>
#include <cstdlib>

using android::OK;
using android::sp;
using android::status_t;
using android::hardware::configureRpcThreadpool;
using android::hardware::joinRpcThreadpool;
using android::hardware::media::omx::V1_0::IOmx;
using android::hardware::media::omx::V1_0::IOmxStore;
namespace implementation = android::hardware::media::omx::V1_0::implementation;

int main() {
    std::printf("mtk-omx-hal: starting (32-bit)\n");
    std::fflush(stdout);

    android::ProcessState::initWithDriver("/dev/hwbinder");
    android::ProcessState::self()->startThreadPool();

    configureRpcThreadpool(64, false);

    sp<IOmx> omx = new implementation::Omx();
    if (omx == nullptr) {
        std::printf("mtk-omx-hal: cannot create IOmx\n");
        return 1;
    }

    if (getenv("MTK_OMX_SELFTEST") != nullptr) {
        size_t n = 0;
        omx->listNodes([&](android::hardware::media::omx::V1_0::Status,
                           const android::hardware::hidl_vec<IOmx::ComponentInfo> &nodes) {
            n = nodes.size();
        });
        std::printf("mtk-omx-hal: SELFTEST listNodes=%zu\n", n);
        std::fflush(stdout);
    }

    status_t rc = omx->registerAsService();
    std::printf("mtk-omx-hal: IOmx register rc=%d\n", rc);
    if (rc != OK) return 2;

    sp<IOmxStore> store = new implementation::OmxStore(omx);
    if (store == nullptr) {
        std::printf("mtk-omx-hal: cannot create IOmxStore\n");
        return 3;
    }
    rc = store->registerAsService();
    std::printf("mtk-omx-hal: IOmxStore register rc=%d\n", rc);
    if (rc != OK) return 4;

    std::printf("mtk-omx-hal: registered, joining thread pool\n");
    std::fflush(stdout);
    joinRpcThreadpool();
    return 0;
}
