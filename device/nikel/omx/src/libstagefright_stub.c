/*
 * Stub libstagefright.so for the vendor (sphal) namespace.
 *
 * libMtkOmxVdecEx.so has DT_NEEDED libstagefright.so but the Android 6 video
 * decoder references no symbols from it (checked with nm -D --undefined-only;
 * only libutils/libui/RefBase symbols are used). On Android 15 the real
 * libstagefright.so pulls an Apex-heavy dependency chain (libandroidicu,
 * libnativehelper, libcodec2, ...) that the isolated "sphal" linker namespace
 * cannot see. Providing a symbol-less stub with the same SONAME satisfies the
 * ELF loader without dragging that chain into /vendor/lib.
 *
 * Build:
 *   armv7a-linux-androideabi35-clang -shared -fPIC -Wl,-soname,libstagefright.so \
 *     libstagefright_stub.c -o libstagefright.so
 */
int mtk_stub_libstagefright;

int mtk_stub_libstagefright_anchor(void) {
    return 0;
}
