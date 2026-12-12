#!/bin/sh
# Repack the stable kexec ramdisk with the RGBA Codec2 decoders and the
# deferred 32-bit gralloc mapper.
#
#   usage: repack-boot-ramdisk.sh BASE_RD OUT_RD
#
# Inputs (all in this repo):
#   out/libcodec2_soft_avcdec.so            fc828b3d...
#   out/libcodec2_soft_hevcdec.so           39f3eb29...
#   ../graphics/gralloc/out/mapper.nikel.arm32.so  7d4622d9...
#   nikel-swcodec-rgba.rc
#   nikel-swcodec-shutdown.sh
#
# Layout in the ramdisk:
#   /vendor/lib64/nikel-swcodec/libcodec2_soft_{avc,hevc}dec.so
#   /vendor/lib32/nikel-swcodec/mapper.nikel.arm32.so
#   /vendor/etc/init/nikel-swcodec-rgba.rc
#   /vendor/bin/nikel-swcodec-shutdown.sh
#
# The 32-bit mapper is deliberately NOT under /vendor/lib/hw in the archive;
# init binds it there only after sys.boot_completed.
set -eu

[ $# -eq 2 ] || { echo "usage: $0 BASE_RD OUT_RD" >&2; exit 2; }
BASE_RD=$1
OUT_RD=$2
case "$OUT_RD" in
    /*) ;;
    *) OUT_RD="$(pwd)/$OUT_RD" ;;
esac

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
GRALLOC="$HERE/../../graphics/gralloc/out"

AVC=${AVC_LIB:-"$HERE/out/libcodec2_soft_avcdec.so"}
HEVC=${HEVC_LIB:-"$HERE/out/libcodec2_soft_hevcdec.so"}
MAPPER32="$GRALLOC/mapper.nikel.arm32.so"
RC="$HERE/nikel-swcodec-rgba.rc"
SHUTDOWN="$HERE/nikel-swcodec-shutdown.sh"
AVC_SHA=${AVC_SHA:-fc828b3d47e9c613014951302c221d1d2357d95f3efc666e6f1066df6d33b23c}
HEVC_SHA=${HEVC_SHA:-39f3eb29820c47015f4450e3c47c65fedb0dcf786ca4f4275a3df5584217a674}

want() {
    file=$1
    hash=$2
    [ -f "$file" ] || { echo "missing $file" >&2; exit 1; }
    got=$(sha256sum "$file" | awk '{print $1}')
    [ "$got" = "$hash" ] || {
        echo "$file: hash $got, want $hash" >&2
        exit 1
    }
}

want "$AVC"     "$AVC_SHA"
want "$HEVC"    "$HEVC_SHA"
want "$MAPPER32" 7d4622d9802edcc6e0eaa7ebbd4761c7bcfa540e30075a8168d378596dbfc9b5

TMP=$(mktemp -d /tmp/opencode/rd-swcodec.XXXXXX)
trap 'rm -rf "$TMP"' EXIT

zstd -dc "$BASE_RD" | (cd "$TMP" && cpio -idm --quiet)

VD="$TMP/vendor-ramdisk"
mkdir -p "$VD/lib64/nikel-swcodec" "$VD/lib32/nikel-swcodec" \
         "$VD/etc/init" "$VD/bin"
install -m 0644 "$AVC"      "$VD/lib64/nikel-swcodec/libcodec2_soft_avcdec.so"
install -m 0644 "$HEVC"     "$VD/lib64/nikel-swcodec/libcodec2_soft_hevcdec.so"
install -m 0644 "$MAPPER32" "$VD/lib32/nikel-swcodec/mapper.nikel.arm32.so"
install -m 0644 "$RC"       "$VD/etc/init/nikel-swcodec-rgba.rc"
install -m 0755 "$SHUTDOWN" "$VD/bin/nikel-swcodec-shutdown.sh"

chmod -R go-w "$TMP"
chmod 0755 "$TMP"

# Deterministic archive: stable byte order and owner/mtime from the source.
( cd "$TMP" && find . -print | LC_ALL=C sort | \
    cpio -o -H newc --owner=0:0 --quiet 2>/dev/null | \
    zstd -19 -q -c > "$OUT_RD" )

zstd -t "$OUT_RD" >/dev/null
echo "wrote $OUT_RD: $(stat -c %s "$OUT_RD") bytes"
echo "sha256 $(sha256sum "$OUT_RD" | awk '{print $1}')"
