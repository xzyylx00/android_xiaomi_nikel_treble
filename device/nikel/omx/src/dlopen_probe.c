// dlopen(RTLD_NOW) probe: prints dlerror() verbatim, which names the first
// unresolved symbol for the Android 6 MTK blobs on the Android 15 GSI.
#include <dlfcn.h>
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("usage: %s <lib.so> [lib2.so ...]\n", argv[0]);
        return 1;
    }
    int rc = 0;
    for (int i = 1; i < argc; ++i) {
        void *h = dlopen(argv[i], RTLD_NOW);
        if (h == NULL) {
            printf("FAIL %s: %s\n", argv[i], dlerror());
            rc = 2;
        } else {
            printf("OK   %s -> %p\n", argv[i], h);
        }
    }
    return rc;
}
