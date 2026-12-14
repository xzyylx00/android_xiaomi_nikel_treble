// 32-bit test of the Android 15 server-side OMX path without hwservicemanager:
// instantiates implementation::Omx() (which runs OMXStore::addVendorPlugin,
// i.e. loads libstagefrighthw.so), lists nodes, then builds
// implementation::OmxStore with our staged XML dir and lists roles.
//
// This is exactly what android.hardware.media.omx@1.0-service does; only the
// HIDL registration is skipped, so it can run before a VINTF fragment exists.

#include <media/stagefright/omx/1.0/Omx.h>
#include <media/stagefright/omx/1.0/OmxStore.h>

#include <cstdio>
#include <vector>
#include <string>

using android::sp;
using android::hardware::hidl_string;
using android::hardware::hidl_vec;
using android::hardware::media::omx::V1_0::IOmx;
using android::hardware::media::omx::V1_0::IOmxStore;
using android::hardware::media::omx::V1_0::Status;
namespace implementation = android::hardware::media::omx::V1_0::implementation;

int main(int argc, char **argv) {
    const char *xmlDir = (argc > 1) ? argv[1] : "/data/local/tmp/omx/etc";

    sp<IOmx> omx = new implementation::Omx();
    if (omx == nullptr) {
        std::printf("FAIL new Omx\n");
        return 1;
    }

    size_t nodeCount = 0;
    omx->listNodes([&](Status status,
                       const hidl_vec<IOmx::ComponentInfo> &nodes) {
        std::printf("listNodes status=%d n=%zu\n", (int)status, nodes.size());
        for (size_t i = 0; i < nodes.size(); ++i) {
            std::printf("NODE %s\n", nodes[i].mName.c_str());
            nodeCount++;
        }
    });
    std::printf("TOTAL_NODES %zu\n", nodeCount);

    std::vector<std::string> dirs = {xmlDir};
    std::vector<std::string> files = {"media_codecs.xml"};
    sp<IOmxStore> store = new implementation::OmxStore(omx, "default", dirs, files, nullptr);

    store->listRoles([](const hidl_vec<IOmxStore::RoleInfo> &roles) {
        std::printf("listRoles n=%zu\n", roles.size());
        for (size_t i = 0; i < roles.size(); ++i) {
            std::printf("ROLE %s enc=%d nodes=%zu\n", roles[i].role.c_str(),
                        (int)roles[i].isEncoder, roles[i].nodes.size());
            for (size_t j = 0; j < roles[i].nodes.size(); ++j) {
                std::printf("  XMLNODE %s\n", roles[i].nodes[j].name.c_str());
            }
        }
    });

    store->getNodePrefix([](const hidl_string &prefix) {
        std::printf("PREFIX '%s'\n", prefix.c_str());
    });

    std::fflush(stdout);
    return nodeCount ? 0 : 2;
}
