// 32-bit ARM test: ask the MTK OMX plugin to create a real component handle.
// Without /dev/Vcodec this is expected to fail inside the vendor decoder,
// but it exercises the full dependency closure (VdecEx/Venc -> codec drv,
// ion_mtk, gem, dpframework, ...) and shows exactly where it stops.

#include <media/hardware/OMXPluginBase.h>

#include <dlfcn.h>
#include <cstdio>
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
    const char *name = (argc > 1) ? argv[1] : "OMX.MTK.VIDEO.DECODER.AVC";

    void *handle = dlopen("libstagefrighthw.so", RTLD_NOW);
    if (handle == nullptr) {
        std::printf("FAIL dlopen: %s\n", dlerror());
        return 1;
    }
    CreateOMXPluginFunc create =
            (CreateOMXPluginFunc)dlsym(handle, "_ZN7android15createOMXPluginEv");
    if (create == nullptr) create = (CreateOMXPluginFunc)dlsym(handle, "createOMXPlugin");
    android::OMXPluginBase *plugin = create ? create() : nullptr;
    if (plugin == nullptr) {
        std::printf("FAIL plugin\n");
        return 2;
    }

    OMX_CALLBACKTYPE cbs = {onEvent, onEmpty, onFill};
    OMX_COMPONENTTYPE *comp = nullptr;
    OMX_ERRORTYPE err = plugin->makeComponentInstance(name, &cbs, nullptr, &comp);
    std::printf("makeComponentInstance(%s) err=0x%08x comp=%p\n", name, err, comp);

    std::fflush(stdout);
    if (err == OMX_ErrorNone) {
        OMX_ERRORTYPE derr = plugin->destroyComponentInstance(comp);
        std::printf("destroyComponentInstance err=0x%08x\n", derr);
        std::fflush(stdout);
        _exit(0);
    }
    _exit(3);
}
