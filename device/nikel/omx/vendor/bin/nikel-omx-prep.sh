#!/system/bin/sh
# Materialise the 32-bit platform libraries the vendor OMX HAL needs as REAL
# files under /vendor/lib.
#
# The isolated vendor linker namespace only searches /vendor/lib (and
# /vendor/lib/hw/egl).  A symlink in /vendor/lib that points at
# /system/lib/<lib> is re-resolved to /system/lib, which is outside the
# namespace's permitted paths, so the loader reports the library as
# inaccessible.  Copying the ELF as a real file keeps the namespace happy.
#
# The list is generated from a working A15 GSI and covers the actual runtime
# closure of the 32-bit OMX service and the MTK OMX components (libui,
# libgui, libhidlbase, libstagefright_omx, the HIDL media/graphics stubs, ...).
# libc/libm/libdl/ld-android are deliberately NOT copied: the process must
# share the already-loaded platform instances.
set -u

DEST=/vendor/lib
SRC=/system/lib
LIST=/vendor/etc/nikel-omx32-real.txt

# The OMX service runs as uid mediacodec, while /proc/m4u is created by the
# codec driver as root-only 0444.  SELinux is permissive; make the nodes
# usable for both the vcodec and m4u ioctl ABIs.
chmod 666 /proc/m4u /dev/m4u /dev/Vcodec /dev/ion 2>/dev/null

n=0
while read -r f; do
    case "$f" in ''|'#'*) continue ;; esac
    if [ ! -e "$SRC/$f" ]; then
        echo "nikel-omx-prep: missing $SRC/$f" > /dev/kmsg
        continue
    fi
    # Already a real file (vendor blob or previous run): keep it.
    if [ -f "$DEST/$f" ] && [ ! -L "$DEST/$f" ]; then
        continue
    fi
    rm -f "$DEST/$f"
    if cp "$SRC/$f" "$DEST/$f"; then
        chmod 644 "$DEST/$f"
        n=$((n + 1))
    else
        echo "nikel-omx-prep: copy $f failed" > /dev/kmsg
    fi
done < "$LIST"

echo "nikel-omx-prep: copied $n 32-bit platform libraries" > /dev/kmsg
exit 0
