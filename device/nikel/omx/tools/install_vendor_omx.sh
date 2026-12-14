#!/system/bin/sh
# Install the staged MTK OMX set into a writable /vendor (vendor ramdisk).
# NOT run by this investigation: the probe used /data/local/tmp + a private
# mount namespace instead. Review paths and SELinux labels before using.
#
# usage: install_vendor_omx.sh <staged-root>   (default: dir of this script/..)
set -eu

SRC="${1:-$(cd "$(dirname "$0")/.." && pwd)}"
DST="${DST:-/vendor}"

echo "installing from $SRC to $DST"
mkdir -p "$DST/lib" "$DST/bin/hw" "$DST/etc/init" "$DST/etc/vintf/manifest"

# --- vendor blobs -----------------------------------------------------------
cp -f "$SRC"/lib/*.so "$DST/lib/"
chmod 644 "$DST"/lib/*.so

# 32-bit platform libs that the isolated "sphal" namespace must be able to
# find. Symlinks are verified to work; the already-loaded libc/libm/libdl/
# libc++ instances are shared, so do not copy those.
while read -r name; do
    case "$name" in ''|\#*) continue ;; esac
    [ -e "$DST/lib/$name" ] && continue
    ln -sf "/system/lib/$name" "$DST/lib/$name"
done < "$SRC/lib/system32-libs.txt"

# --- config -----------------------------------------------------------------
cp -f "$SRC"/etc/mtk_omx_core.cfg \
      "$SRC"/etc/media_codecs.xml \
      "$SRC"/etc/media_codecs_mediatek_video.xml \
      "$DST/etc/"
chmod 644 "$DST"/etc/mtk_omx_core.cfg "$DST"/etc/media_codecs*.xml

# --- service ----------------------------------------------------------------
cp -f "$SRC"/bin/hw/android.hardware.media.omx@1.0-service "$DST/bin/hw/"
chmod 755 "$DST/bin/hw/android.hardware.media.omx@1.0-service"

cp -f "$SRC"/etc/init/android.hardware.media.omx@1.0-service.rc "$DST/etc/init/"
chmod 644 "$DST/etc/init/android.hardware.media.omx@1.0-service.rc"

cp -f "$SRC"/etc/vintf/manifest/android.hardware.media.omx-service.nikel.xml \
      "$DST/etc/vintf/manifest/"
chmod 644 "$DST/etc/vintf/manifest/android.hardware.media.omx-service.nikel.xml"

echo "done. reboot (or 'setprop ctl.start vendor.media.omx') to load the HAL."
