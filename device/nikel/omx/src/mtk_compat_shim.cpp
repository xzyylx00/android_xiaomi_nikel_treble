/*
 * Tiny 32-bit compat shim for the Android 6 MTK media blobs on Android 15.
 *
 * Symbols the GSI no longer exports (or exports only as a non-default
 * LIBC_PRIVATE version, which an unversioned Android 6 reference cannot bind):
 *
 *  - __xlog_buf_printf      MTK liblog extension, logging only -> no-op
 *  - __pthread_gettid       used by libvcodecdrv, unversioned ref -> gettid()
 *  - android::String8::setPathName  removed in Android 15; libgem only uses
 *                           it to stash a debug name -> String8::setTo()
 *  - android::AppOpsManager ctor/permissionToOpCode  libgem secure-buffer
 *                           path; stub returns "no permission" (-1)
 *  - android::CallStack     debug dumps only -> no-op
 *  - fopen redirect         stock libMtkOmxCore.so hardcodes
 *                           /system/etc/mtk_omx_core.cfg; /system is ro on
 *                           the GSI. The vendor copy is patched to
 *                           /vendor/etc; for the /data/local/tmp probe the
 *                           path is redirected via MTK_OMX_CFG.
 *  - drvb_crack_heap        MTK DRVB platform-attestation failure path; see
 *                           the comment on the definition below.
 *
 * Build:
 *   armv7a-linux-androideabi35-clang++ -shared -fPIC -fno-rtti -O2 \
 *     -I <AOSP>/system/core/libutils/include -I <AOSP>/system/libbase/include \
 *     mtk_compat_shim.cpp -o libmtkomx_shim.so -lutils -llog -ldl
 */
#include <android/log.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>

extern "C" {

/* MTK liblog extension.  libMtkOmxVdecEx imports it, but the Android 6
 * signature is not documented here and the important OMX messages already go
 * through __android_log_print.  Keep it a harmless sink (the preload has to
 * define it or the blob component fails to load). */
int __xlog_buf_printf(void) {
    return 0;
}

/* libvcodecdrv calls this through the libvcodec_utility symbol.  Stock
 * libvcodec_utility ships it compiled out (a bare "return 0"), which hides
 * every VAL message.  Interpose it so the decode path is visible. */
int VCodecPrintf(intptr_t level_or_fmt, ...) {
    int level = ANDROID_LOG_DEBUG;
    const char *fmt;

    va_list ap;
    va_start(ap, level_or_fmt);
    if (level_or_fmt > 0 && level_or_fmt < 0x10000) {
        level = (int)level_or_fmt;
        fmt = va_arg(ap, const char *);
    } else {
        fmt = (const char *)level_or_fmt;
    }
    if (fmt != NULL) {
        __android_log_vprint(level, "VCodecPrintf", fmt, ap);
    }
    va_end(ap);
    return 0;
}

/* MTK DRVB platform attestation, and why its failure path has to be cut.
 *
 * At every codec instance init libvcodecdrv runs the "FC" handshake
 * (drvb_fc_prepare -> sec_drv_base_check in libmtk_drvb.so ->
 * drvb_fc_respond).  sec_drv_base_check attests the platform through
 * /sys/bus/platform/drivers/dev_info/dev_info and a signed "secure driver"
 * base address.  That driver does not exist on this port (TEE and the secure
 * platform are deferred), so the attestation can never match here.
 *
 * The mismatch path is drvb_fc_respond() -> drvb_error(0xdeaddead) ->
 * drvb_crack_heap(index, 0xddeeaadd).  drvb_crack_heap does NOT write to a
 * caller-supplied buffer: it indexes off its own stack pointer,
 *
 *     *(uint32_t *)(sp + 4 + 4 * index) = 0xddeeaadd;
 *
 * with a time-seeded random index in [100, 580] and six 16-byte-strided
 * stores, i.e. it deliberately scribbles up to ~2.3 KB above its own frame.
 * When that random window lands in a live caller frame it overwrites
 * MtkOmxVdec::InitVideoDecodeHW's output pointers or its stack canary, giving
 * the intermittent SIGSEGV / __stack_chk_fail at codec init (measured ~2-4
 * failures per 12 restart+decode cycles, 0 per 10 decodes on a live
 * instance; the poisoned slots were always in InitVideoDecodeHW's frame,
 * 0xddeeaadd at stride 16).
 *
 * drvb_error() is the only caller of drvb_crack_heap(), and drvb_fc's result
 * is ignored by the decoder, so suppressing just this writer removes the
 * corruption without touching decode behaviour or hiding a real error. */
void drvb_crack_heap(int index, unsigned int value) {
    static int reported;
    if (reported == 0) {
        reported = 1;
        __android_log_print(ANDROID_LOG_WARN, "mtkomx-shim",
                            "suppressed DRVB stack poison (idx=%d val=0x%08x): "
                            "platform base check failed", index, value);
        if (getenv("MTK_OMX_TRACE") != NULL) {
            fprintf(stderr,
                    "[mtk-trace] drvb_crack_heap(idx=%d, val=0x%08x) suppressed\n",
                    index, value);
        }
    }
}

int __pthread_gettid(pthread_t thr) {
    if (pthread_equal(thr, pthread_self())) {
        return gettid();
    }
    return 0;
}

/* bool/status_t String8::setPathName(const char*) */
int _ZN7android7String811setPathNameEPKc(void *self, const char *name) {
    typedef int (*SetTo)(void *, const char *);
    static SetTo set_to;
    if (set_to == NULL) {
        set_to = (SetTo)dlsym(RTLD_DEFAULT, "_ZN7android7String87setToEPKc");
    }
    return set_to != NULL ? set_to(self, name) : 0;
}

/* android::AppOpsManager::AppOpsManager() */
void _ZN7android13AppOpsManagerC1Ev(void *) {
}

/* int jniRegisterNativeMethods(JNIEnv*, const char*, const JNINativeMethod*, int)
 * libsechook registers Java methods for the secure-memory service; only used
 * for DRM/secure playback. Stub it instead of pulling libnativehelper from
 * /apex into the isolated vendor namespace. */
int jniRegisterNativeMethods(void *, const char *, const void *, int) {
    return -1;
}

/* int32_t android::AppOpsManager::permissionToOpCode(const String16&) */
int _ZN7android13AppOpsManager18permissionToOpCodeERKNS_8String16E(void *, void *) {
    return -1;
}

/* android::CallStack::CallStack(const char*, int) */
void _ZN7android9CallStackC1EPKci(void *, const char *, int) {
}

/* android::CallStack::~CallStack() */
void _ZN7android9CallStackD1Ev(void *) {
}

/* android::Fence::~Fence() -- Android 15 made this defaulted/inline, but the
 * Android 6 layout is unchanged (vptr + int fd at offset 4). Match the old
 * out-of-line destructor: close the fd if valid. */
void _ZN7android5FenceD1Ev(void *self) {
    int fd = *(int *)((char *)self + 4);
    if (fd != -1) {
        close(fd);
    }
}

void _ZN7android5FenceD2Ev(void *self) {
    _ZN7android5FenceD1Ev(self);
}

/* libgem calls the C++-mangled Android 6 libEGL helper; the GSI exports the
 * function under its C name. Forward to it. */
extern "C" const char *_Z35eglQueryStringImplementationANDROIDPvi(void *dpy, int name);
const char *_Z35eglQueryStringImplementationANDROIDPvi(void *dpy, int name) {
    typedef const char *(*Fn)(void *, int);
    static Fn real = NULL;
    if (real == NULL) {
        real = (Fn)dlsym(RTLD_DEFAULT, "eglQueryStringImplementationANDROID");
    }
    return real ? real(dpy, name) : NULL;
}

/* android::GraphicBuffer::GraphicBuffer(w,h,format,usage)
 * The 4-arg constructor was removed in Android 15 (a std::string name param
 * was added), and the old GraphicBuffer layout lives in stock libgem.so.
 * libMtkOmxVenc.so does not depend on libgem, so forward into libgem with the
 * caller's (Android 6 sized) object. */
static void *graphicBufferCtor() {
    static void *fn = NULL;
    if (fn == NULL) {
        void *h = dlopen("libgem.so", RTLD_NOW | RTLD_GLOBAL);
        if (h != NULL) {
            fn = dlsym(RTLD_NEXT, "_ZN7android13GraphicBufferC1Ejjij");
        }
    }
    return fn;
}

void _ZN7android13GraphicBufferC1Ejjij(void *self, unsigned w, unsigned h,
                                       int format, unsigned usage) {
    typedef void (*Fn)(void *, unsigned, unsigned, int, unsigned);
    Fn real = (Fn)graphicBufferCtor();
    if (real != NULL) {
        real(self, w, h, format, usage);
    }
}

void _ZN7android13GraphicBufferC2Ejjij(void *self, unsigned w, unsigned h,
                                       int format, unsigned usage) {
    _ZN7android13GraphicBufferC1Ejjij(self, w, h, format, usage);
}

FILE *fopen(const char *path, const char *mode) {
    static FILE *(*real_fopen)(const char *, const char *);
    if (real_fopen == NULL) {
        real_fopen = (FILE *(*)(const char *, const char *))dlsym(RTLD_NEXT, "fopen");
    }
    if (path != NULL && strcmp(path, "/system/etc/mtk_omx_core.cfg") == 0) {
        const char *override = getenv("MTK_OMX_CFG");
        if (override != NULL && override[0] != '\0') {
            path = override;
        }
    }
    return real_fopen(path, mode);
}

/* Keeping the Android 6 blobs mapped avoids their __cxa_finalize handlers:
 * libgem's old RefBase/sp<Fence> statics do not survive the Android 15
 * libutils RefBase layout. The HAL service only unloads on shutdown anyway. */
int dlclose(void *handle) {
    (void)handle;
    return 0;
}

static void tracePath(const char *fn, const char *path) {
    if (path != NULL && getenv("MTK_OMX_TRACE") != NULL) {
        fprintf(stderr, "[mtk-trace] %s(%s)\n", fn, path);
    }
}

/* The stock MTK 3.18 dev_info driver is absent.  libvcodecdrv opens
 * /sys/bus/platform/drivers/dev_info/dev_info to decide whether to cap the
 * decoder at 720p, whether HEVC is disabled, etc.  On open failure it sets
 * the 720p cap; that makes MediaCodecInfo report only 5120 macroblocks, so
 * Android 15's ScreenMediaRecorder rejects the 1080x1920 display and screen
 * recording cannot start.  Provide a synthetic all-zero dev_info blob: the
 * decoder then reports its full 1080p/4K capability (the same hardware path
 * has been decode-tested at 720p and the eFuse bits are only platform
 * restrictions, not a hardware capability probe). */
static int fakeDevInfoOpen(void) {
    int fd = (int)syscall(__NR_memfd_create, "dev_info", 0);
    if (fd < 0) {
        return -1;
    }
    unsigned char data[0x194] = {0};
    /* Offset 0x10 flags seen by eVDecDrvQueryCapability:
     * bit 13,14,15; bit 15 clear with the property default of 1 keeps the
     * >1080p (and therefore 1080p) path enabled. */
    static int logged;
    if (!logged) {
        logged = 1;
        __android_log_print(ANDROID_LOG_INFO, "mtkomx-shim",
                            "serving synthetic dev_info (%zu bytes, flags=0)",
                            sizeof(data));
    }
    if (write(fd, data, sizeof(data)) != (ssize_t)sizeof(data)) {
        close(fd);
        return -1;
    }
    lseek(fd, 0, SEEK_SET);
    return fd;
}

int open(const char *path, int flags, ...) {
    static int (*real_open)(const char *, int, ...);
    if (real_open == NULL) {
        real_open = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
    }
    if (path != NULL &&
        strcmp(path, "/sys/bus/platform/drivers/dev_info/dev_info") == 0) {
        int fd = fakeDevInfoOpen();
        if (fd >= 0) {
            tracePath("open(fake dev_info)", path);
            return fd;
        }
    }
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    tracePath("open", path);
    int fd = real_open(path, flags, mode);
    if (getenv("MTK_OMX_TRACE") != NULL && path != NULL &&
        (strstr(path, "Vcodec") != NULL || strstr(path, "m4u") != NULL ||
         strstr(path, "ion") != NULL)) {
        fprintf(stderr, "[mtk-trace] open(%s) = %d (errno %d)\n", path, fd, errno);
    }
    return fd;
}

int openat(int dirfd, const char *path, int flags, ...) {
    static int (*real_openat)(int, const char *, int, ...);
    if (real_openat == NULL) {
        real_openat = (int (*)(int, const char *, int, ...))dlsym(RTLD_NEXT, "openat");
    }
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    tracePath("openat", path);
    return real_openat(dirfd, path, flags, mode);
}

/* Trace VCODEC ioctls only (MFV_IOC_MAGIC 'M' in the low byte).  This shows
 * the exact command sequence the stock HAL sends, including the ones routed
 * through the 32-bit compat handler. */
int ioctl(int fd, int req, ...) {
    static int (*real_ioctl)(int, int, ...);
    if (real_ioctl == NULL) {
        real_ioctl = (int (*)(int, int, ...))dlsym(RTLD_NEXT, "ioctl");
    }
    va_list ap;
    va_start(ap, req);
    unsigned long arg = va_arg(ap, unsigned long);
    va_end(ap);
    unsigned long ureq = (unsigned int)req;
    int ret = real_ioctl(fd, req, arg);
    if (((ureq >> 8) & 0xffUL) == 0x4dUL && getenv("MTK_OMX_TRACE") != NULL) {
        fprintf(stderr, "[mtk-trace] ioctl(fd=%d, req=0x%lx, arg=0x%lx) = %d (errno %d)\n",
                fd, ureq, arg, ret, ret < 0 ? errno : 0);
    }
    return ret;
}

static void traceMmap(const char *name, void *ret, size_t len, int fd, long long off) {
    if (getenv("MTK_OMX_TRACE") == NULL) {
        return;
    }
    if (ret == MAP_FAILED || fd >= 0) {
        fprintf(stderr, "[mtk-trace] %s(len=0x%zx, fd=%d, off=0x%llx) = %p (errno %d)\n",
                name, len, fd, off, ret, ret == MAP_FAILED ? errno : 0);
    }
}

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    static void *(*real_mmap)(void *, size_t, int, int, int, off_t);
    if (real_mmap == NULL) {
        real_mmap = (void *(*)(void *, size_t, int, int, int, off_t))dlsym(RTLD_NEXT, "mmap");
    }
    void *ret = real_mmap(addr, len, prot, flags, fd, off);
    traceMmap("mmap", ret, len, fd, (long long)off);
    return ret;
}

void *mmap64(void *addr, size_t len, int prot, int flags, int fd, off64_t off) {
    static void *(*real_mmap64)(void *, size_t, int, int, int, off64_t);
    if (real_mmap64 == NULL) {
        real_mmap64 = (void *(*)(void *, size_t, int, int, int, off64_t))dlsym(RTLD_NEXT, "mmap64");
    }
    void *ret = real_mmap64(addr, len, prot, flags, fd, off);
    traceMmap("mmap64", ret, len, fd, (long long)off);
    return ret;
}

#ifdef NIKEL_STACKCHK_DIAG
/* Diagnostic build only (-DNIKEL_STACKCHK_DIAG).
 *
 * The MTK blobs abort on a stack-canary mismatch in eHalInit /
 * MtkOmxVdec::InitVideoDecodeHW.  Interpose __stack_chk_fail so the failing
 * frame can be dumped from logcat instead of from a tombstone (the tombstone
 * only prints the abort() frame).  Our own frame is a few words below the
 * caller's, so a dump starting slightly below sp covers the caller's locals,
 * its canary slot and the return address slots above it. */
extern uintptr_t __stack_chk_guard;

static void dumpWords(uintptr_t from, uintptr_t to) {
    char line[160];
    for (uintptr_t a = from; a < to; a += 16) {
        int n = snprintf(line, sizeof(line), "%08x:", (unsigned)a);
        for (int i = 0; i < 16 && a + (uintptr_t)i + 4 <= to; i += 4) {
            n += snprintf(line + n, sizeof(line) - (size_t)n, " %08x",
                          *(volatile uint32_t *)(a + (uintptr_t)i));
        }
        __android_log_write(ANDROID_LOG_ERROR, "StackChk", line);
    }
}

void __stack_chk_fail(void) {
    uintptr_t sp;
    __asm__ __volatile__("mov %0, sp" : "=r"(sp));
    char hdr[192];
    snprintf(hdr, sizeof(hdr), "abort ret=%p sp=%08x guard=%08x",
             __builtin_return_address(0), (unsigned)sp, (unsigned)__stack_chk_guard);
    __android_log_write(ANDROID_LOG_ERROR, "StackChk", hdr);
    uintptr_t base = sp & ~(uintptr_t)3;
    dumpWords(base - 0x40, base + 0x500);

    /* logd delivery proved unreliable for this process, so also append the
     * dump to a pre-created 0666 file (see NOTES.md for the setup step). */
    int fd = open("/data/local/tmp/stackchk.txt", O_WRONLY | O_APPEND);
    if (fd >= 0) {
        char line[160];
        char tname[32] = "?";
        pthread_getname_np(pthread_self(), tname, sizeof(tname));
        int n = snprintf(line, sizeof(line), "ABORT ret=%p sp=%08x guard=%08x tid=%d th=%s\n",
                         __builtin_return_address(0), (unsigned)sp,
                         (unsigned)__stack_chk_guard, gettid(), tname);
        write(fd, line, (size_t)n);

        /* which library/offset is the check site? */
        void *ra = __builtin_return_address(0);
        Dl_info di;
        if (dladdr(ra, &di) && di.dli_fbase) {
            n = snprintf(line, sizeof(line), "SITE %s+0x%x\n",
                         di.dli_fname ? di.dli_fname : "?",
                         (unsigned)((uintptr_t)ra - (uintptr_t)di.dli_fbase));
            write(fd, line, (size_t)n);
        }

        /* full map table so every address in the dump can be attributed */
        int mfd = open("/proc/self/maps", O_RDONLY);
        if (mfd >= 0) {
            char buf[512];
            ssize_t r;
            write(fd, "MAPS\n", 5);
            while ((r = read(mfd, buf, sizeof(buf))) > 0) write(fd, buf, (size_t)r);
            write(fd, "\n", 1);
            close(mfd);
        }
        for (uintptr_t a = base - 0x40; a < base + 0x500; a += 32) {
            n = snprintf(line, sizeof(line), "%08x:", (unsigned)a);
            for (int i = 0; i < 32 && a + (uintptr_t)i + 4 <= base + 0x500; i += 4) {
                n += snprintf(line + n, sizeof(line) - (size_t)n, " %08x",
                              *(volatile uint32_t *)(a + (uintptr_t)i));
            }
            line[n++] = '\n';
            write(fd, line, (size_t)n);
        }
        close(fd);
    }
    abort();
}
#endif

}  // extern "C"
