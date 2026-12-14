// 32-bit ARM test: load stock MTK libstagefrighthw.so the same way
// Android 15's OMXStore::addVendorPlugin() does, then enumerate components
// and roles through the vendor OMXPluginBase ABI.
//
// Build (NDK r27c):
//   armv7a-linux-androideabi35-clang++ -fPIE -pie -std=c++17 \
//     -I <AOSP>/frameworks/native/headers/media_plugin \
//     -I <AOSP>/system/core/libutils/include \
//     -L <gsi32-libs> -lutils -llog -ldl omx_enum.cpp -o omx_enum

#include <media/hardware/OMXPluginBase.h>
#include <utils/String8.h>
#include <utils/Vector.h>

#include <dlfcn.h>
#include <cstdio>
#include <cstring>

typedef android::OMXPluginBase *(*CreateOMXPluginFunc)();

int main(int argc, char **argv) {
    const char *lib = (argc > 1) ? argv[1] : "libstagefrighthw.so";

    void *handle = dlopen(lib, RTLD_NOW);
    if (handle == nullptr) {
        std::printf("FAIL dlopen(%s): %s\n", lib, dlerror());
        return 1;
    }
    std::printf("OK dlopen(%s) = %p\n", lib, handle);

    CreateOMXPluginFunc create =
            (CreateOMXPluginFunc)dlsym(handle, "_ZN7android15createOMXPluginEv");
    if (create == nullptr) {
        create = (CreateOMXPluginFunc)dlsym(handle, "createOMXPlugin");
    }
    if (create == nullptr) {
        std::printf("FAIL dlsym(createOMXPlugin): %s\n", dlerror());
        return 2;
    }

    android::OMXPluginBase *plugin = create();
    if (plugin == nullptr) {
        std::printf("FAIL createOMXPlugin() returned null\n");
        return 3;
    }
    std::printf("OK plugin=%p\n", plugin);

    char name[128];
    OMX_U32 index = 0;
    OMX_ERRORTYPE err;
    unsigned count = 0;
    while ((err = plugin->enumerateComponents(name, sizeof(name), index)) ==
           OMX_ErrorNone) {
        std::printf("COMP[%u] %s\n", index, name);

        android::Vector<android::String8> roles;
        OMX_ERRORTYPE rerr = plugin->getRolesOfComponent(name, &roles);
        std::printf("  roles err=0x%08x n=%zu\n", rerr, roles.size());
        for (size_t i = 0; i < roles.size(); ++i) {
            std::printf("    role %s\n", roles[i].c_str());
        }
        ++index;
        ++count;
    }
    std::printf("ENUM_END index=%u err=0x%08x\n", index, err);
    std::printf("TOTAL %u components\n", count);

    // Do not destroy: the plugin may be static; exiting is enough for a probe.
    return count ? 0 : 4;
}
