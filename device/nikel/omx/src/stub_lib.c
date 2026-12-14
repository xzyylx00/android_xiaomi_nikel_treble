/*
 * Empty stub libraries used to satisfy DT_NEEDED entries of the Android 6
 * MTK blobs inside the isolated "sphal" linker namespace. The real Android 15
 * libraries live in /apex (libnativehelper) or drag in TEE/secure-world code
 * (libMcClient) that would need a much larger copy of the platform stack.
 * None of the symbols from these libraries are used on the normal (non-secure)
 * decode/encode path; libsechook's jniRegisterNativeMethods is provided by
 * libmtkomx_shim.so instead.
 *
 * Build one per SONAME, e.g.:
 *   clang -shared -fPIC -Wl,-soname,libnativehelper.so stub_lib.c -o libnativehelper.so
 */
int mtk_stub_anchor;

int mtk_stub_anchor_fn(void) {
    return 0;
}
