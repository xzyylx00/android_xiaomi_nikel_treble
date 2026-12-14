// Run a program in a private mount namespace with one directory bind-mounted
// over another, so the Android linker's "sphal" namespace (which searches
// /vendor/lib) can see the staged OMX blobs without installing them.
//
// usage: ns_run <srcdir> <dstdir> <prog> [args...]
#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <sys/mount.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: %s <srcdir> <dstdir> <prog> [args...]\n", argv[0]);
        return 1;
    }
    if (unshare(CLONE_NEWNS) != 0) {
        perror("unshare");
        return 2;
    }
    if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) != 0) {
        perror("mount private");
        return 3;
    }
    if (mount(argv[1], argv[2], NULL, MS_BIND | MS_REC, NULL) != 0) {
        perror("mount bind");
        return 4;
    }
    execv(argv[3], &argv[3]);
    perror("execv");
    return 5;
}
