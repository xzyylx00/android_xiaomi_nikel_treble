// Same probe as omx_create, but loads the vendor plugin through
// android_load_sphal_library(), i.e. exactly how Android 15's
// OMXStore::addVendorPlugin() loads it (sphal linker namespace, /vendor/lib).
//
// usage: sphal_probe [component-name]

#include <media/hardware/OMXPluginBase.h>
#include <vndksupport/linker.h>

#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <unistd.h>

typedef android::OMXPluginBase *(*CreateOMXPluginFunc)();

static OMX_ERRORTYPE onEvent(OMX_HANDLETYPE, OMX_PTR, OMX_EVENTTYPE e,
                             OMX_U32, OMX_U32, OMX_PTR) {
    std::printf("  callback event=0x%x\n", e);
    return OMX_ErrorNone;
}
static OMX_ERRORTYPE onEmpty(OMX_HANDLETYPE, OMX_PTR, OMX_BUFFERHEADERTYPE *) {
    return OMX_ErrorNone;
}
static OMX_ERRORTYPE onFill(OMX_HANDLETYPE, OMX_PTR, OMX_BUFFERHEADERTYPE *) {
    return OMX_ErrorNone;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--load") == 0) {
        const char *lib = (argc > 2) ? argv[2] : "libstagefrighthw.so";
        void *h = android_load_sphal_library(lib, RTLD_NOW);
        if (h == nullptr) {
            std::printf("FAIL sphal load %s: %s\n", lib, dlerror());
            return 1;
        }
        std::printf("OK sphal load %s = %p\n", lib, h);
        std::fflush(stdout);
        _exit(0);
    }

    const char *name = (argc > 1) ? argv[1] : "OMX.MTK.VIDEO.DECODER.AVC";

    void *handle = android_load_sphal_library("libstagefrighthw.so", RTLD_NOW);
    if (handle == nullptr) {
        std::printf("FAIL android_load_sphal_library: %s\n", dlerror());
        return 1;
    }
    std::printf("OK sphal load libstagefrighthw.so = %p\n", handle);

    CreateOMXPluginFunc create =
            (CreateOMXPluginFunc)dlsym(handle, "_ZN7android15createOMXPluginEv");
    if (create == nullptr) create = (CreateOMXPluginFunc)dlsym(handle, "createOMXPlugin");
    android::OMXPluginBase *plugin = create ? create() : nullptr;
    if (plugin == nullptr) {
        std::printf("FAIL plugin create\n");
        return 2;
    }

    char comp[128];
    OMX_U32 i = 0;
    OMX_ERRORTYPE err;
    unsigned n = 0;
    while ((err = plugin->enumerateComponents(comp, sizeof(comp), i)) == OMX_ErrorNone) {
        ++i;
        ++n;
    }
    std::printf("ENUM %u components, final err=0x%08x\n", n, err);

    OMX_CALLBACKTYPE cbs = {onEvent, onEmpty, onFill};
    OMX_COMPONENTTYPE *c = nullptr;
    err = plugin->makeComponentInstance(name, &cbs, nullptr, &c);
    std::printf("makeComponentInstance(%s) err=0x%08x comp=%p\n", name, err, c);
    if (err == OMX_ErrorNone) {
        err = plugin->destroyComponentInstance(c);
        std::printf("destroyComponentInstance err=0x%08x\n", err);
    }
    std::fflush(stdout);
    _exit(0);
}
