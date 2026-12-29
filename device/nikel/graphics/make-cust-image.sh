#!/bin/sh
# make-cust-image.sh — rebuild the /cust ext4 image (p26) from a base image
# plus the current build outputs, with root ownership, the modes the boot
# scripts expect, and the SELinux label `u:object_r:system_file:s0` on
# every inode (including `/` and `/lost+found`).
#
# Why the ownership/label steps exist: the 2026-12-24 cust.img was built
# from a staging tree that had lost the EGL symlinks and
# `gpu/lib64/hw/mapper.nikel.so`, and `mke2fs -d` on the host ran as the
# unprivileged builder, so the image came out 1000:1000 with no
# security.selinux xattrs.  On the phone that made SurfaceFlinger abort in
# libEGL and then in GraphicBufferMapper, and blocked the audio HAL on
# unlabeled files.  See docs/GREEN-SCREEN-CUST-2026-12-28.md.
#
# Usage (root is required: chown 0:0 and security.* xattrs):
#
#   sudo bash device/nikel/graphics/make-cust-image.sh \
#       [base-image] [out-dir]
#
# Defaults: base out/final/cust.img, out-dir out/final.
# Outputs: <out-dir>/cust.img (543,162,368 B, legacy-compatible ext4) and
# <out-dir>/cust.sparse.img (AOSP img2simg, byte-exact round trip).
#
# Overlaid from the live build outputs (each only when the source exists):
#
#   /kexec/Image           build/p30/Image                          (KERNEL_IMAGE)
#   /kexec/ramdisk.cpio.zst build/p30/ramdisk.cpio.zst             (RAMDISK)
#   /kexec/af_key.ko       $KERNEL_OUT/net/key/af_key.ko            (KERNEL_OUT=out-665)
#   /kexec/SHA256SUMS      regenerated from the files above + cmdline + kexec
#   /gpu/lib64/egl/*       build-gpu/mesa-android-bundle/lib64/egl  (EGL_SRC)
#   /gpu/lib64/hw/mapper.nikel.so  device/nikel/graphics/gralloc/out/mapper.nikel.so
#   /audio/lib64/hw/android.hardware.audio@7.1-impl.ranchu.so
#                          device/nikel/audio/out/                 (AUDIO_HAL_DIR)
#   /audio/lib/modules/*   $KERNEL_OUT/{net/key,sound/soc/...}      (KERNEL_OUT)
#   /audio/SHA256SUMS      regenerated
#   /wifi/bin/wpa_supplicant  port/wifi-supplicant/build-v3/wpa_supplicant
#                          or $WIFI_BIN
#
# Set OVERLAY=0 to keep the base image's /kexec, /audio and /wifi as they
# are (only /gpu and ownership/modes/labels are rebuilt).
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../../.." && pwd)
BASE=${1:-$ROOT/out/final/cust.img}
OUTDIR=${2:-$ROOT/out/final}
WORK=${WORK:-$ROOT/.tmp/cust-build}
SIZE=543162368
LABEL='u:object_r:system_file:s0'
OVERLAY=${OVERLAY:-1}
EGL_SRC=${EGL_SRC:-$ROOT/build-gpu/mesa-android-bundle/lib64/egl}
MAPPER_SRC=${MAPPER_SRC:-$ROOT/device/nikel/graphics/gralloc/out/mapper.nikel.so}
KERNEL_IMAGE=${KERNEL_IMAGE:-$ROOT/build/p30/Image}
RAMDISK=${RAMDISK:-$ROOT/build/p30/ramdisk.cpio.zst}
KERNEL_OUT=${KERNEL_OUT:-$ROOT/out-665}
AUDIO_HAL_DIR=${AUDIO_HAL_DIR:-$ROOT/device/nikel/audio/out}
WIFI_BIN=${WIFI_BIN:-}
if [ -z "$WIFI_BIN" ]; then
	for w in "$ROOT/port/wifi-supplicant/build-r30/wpa_supplicant" \
	         "$ROOT/port/wifi-supplicant/build-v3/wpa_supplicant"; do
		[ -f "$w" ] && { WIFI_BIN=$w; break; }
	done
fi
IMG2SIMG="$ROOT/device/nikel/tools/img2simg"
SIMG2IMG="$ROOT/device/nikel/tools/simg2img"
MKE2FS=/usr/sbin/mke2fs
E2FSCK=/usr/sbin/e2fsck
DEBUGFS=/usr/sbin/debugfs

[ "$(id -u)" = "0" ] || { echo "must run as root (sudo)" >&2; exit 1; }
[ -f "$BASE" ] || { echo "missing base image $BASE" >&2; exit 1; }
[ -x "$IMG2SIMG" ] && [ -x "$SIMG2IMG" ] || {
	echo "missing img2simg/simg2img (run device/nikel/tools/build-libsparse.sh)" >&2
	exit 1
}

STAGE="$WORK/stage"
rm -rf "$WORK"
mkdir -p "$STAGE" "$OUTDIR"

echo "==> extracting $BASE"
"$DEBUGFS" -R "rdump / $STAGE" "$BASE" >/dev/null 2>&1 || true
# rdump may warn about chown when run unprivileged; we are root here.
rm -rf "$STAGE/lost+found"

# The 11 symlinks the EGL loader needs (ro.hardware.egl=mt6797): the
# vendor EGL/GLES stubs dlopen their NEEDED names from the same directory.
if [ -f "$EGL_SRC/libEGL_mt6797.so" ]; then
	echo "==> /cust/gpu from $EGL_SRC"
	rm -rf "$STAGE/gpu"
	mkdir -p "$STAGE/gpu/lib64/egl" "$STAGE/gpu/lib64/hw"
	cp -a "$EGL_SRC/." "$STAGE/gpu/lib64/egl/"
	if [ -f "$MAPPER_SRC" ]; then
		cp -f "$MAPPER_SRC" "$STAGE/gpu/lib64/hw/mapper.nikel.so"
	else
		echo "warning: $MAPPER_SRC missing; keeping base mapper" >&2
		mkdir -p "$STAGE/gpu/lib64/hw"
		"$DEBUGFS" -R "dump /gpu/lib64/hw/mapper.nikel.so $STAGE/gpu/lib64/hw/mapper.nikel.so" "$BASE" >/dev/null 2>&1 || true
	fi
else
	echo "warning: $EGL_SRC missing; keeping base /cust/gpu" >&2
fi

if [ "$OVERLAY" = "1" ]; then
	echo "==> /cust/kexec from build outputs"
	if [ -f "$KERNEL_IMAGE" ]; then
		cp -f "$KERNEL_IMAGE" "$STAGE/kexec/Image"
		echo "    Image: $(stat -c %s "$STAGE/kexec/Image") B"
	else
		echo "warning: missing $KERNEL_IMAGE; keeping base Image" >&2
	fi
	if [ -f "$RAMDISK" ]; then
		cp -f "$RAMDISK" "$STAGE/kexec/ramdisk.cpio.zst"
		echo "    ramdisk: $(stat -c %s "$STAGE/kexec/ramdisk.cpio.zst") B"
	else
		echo "warning: missing $RAMDISK; keeping base ramdisk" >&2
	fi
	if [ -f "$KERNEL_OUT/net/key/af_key.ko" ]; then
		cp -f "$KERNEL_OUT/net/key/af_key.ko" "$STAGE/kexec/af_key.ko"
	fi
	( cd "$STAGE/kexec" && sha256sum Image ramdisk.cpio.zst cmdline af_key.ko kexec > SHA256SUMS )
	echo "    kexec/SHA256SUMS regenerated"

	echo "==> /cust/audio from build outputs"
	AUDIO_HAL=""
	for a in "$AUDIO_HAL_DIR/android.hardware.audio@7.1-impl.ranchu.so" \
	         "$ROOT/.tmp-hal-new/audio/android.hardware.audio@7.1-impl.ranchu.so"; do
		[ -f "$a" ] && { AUDIO_HAL=$a; break; }
	done
	if [ -n "$AUDIO_HAL" ]; then
		mkdir -p "$STAGE/audio/lib64/hw"
		cp -f "$AUDIO_HAL" "$STAGE/audio/lib64/hw/android.hardware.audio@7.1-impl.ranchu.so"
		echo "    audio HAL: $AUDIO_HAL"
	else
		echo "warning: no rebuilt audio HAL found; keeping base one" >&2
	fi
	mkdir -p "$STAGE/audio/lib/modules"
	for pair in \
		"net/key/af_key.ko:af_key.ko" \
		"sound/soc/mediatek/mt6797/mt6797-mt6351.ko:mt6797-mt6351.ko" \
		"sound/soc/codecs/snd-soc-mt6351.ko:snd-soc-mt6351.ko" \
		"sound/soc/mediatek/mt6797/snd-soc-mt6797-afe.ko:snd-soc-mt6797-afe.ko" \
		"sound/soc/mediatek/common/snd-soc-mtk-common.ko:snd-soc-mtk-common.ko"; do
		src="$KERNEL_OUT/${pair%%:*}"
		dst="$STAGE/audio/lib/modules/${pair##*:}"
		if [ -f "$src" ]; then
			cp -f "$src" "$dst"
		else
			echo "warning: missing audio module $src; keeping base one" >&2
		fi
	done
	( cd "$STAGE/audio" && find . -type f ! -name SHA256SUMS -printf '%P\n' | LC_ALL=C sort \
		| xargs -d '\n' sha256sum | sed 's|  |  ./|' > SHA256SUMS )
	echo "    audio/SHA256SUMS regenerated"

	echo "==> /cust/wifi from build outputs"
	if [ -n "$WIFI_BIN" ] && [ -f "$WIFI_BIN" ]; then
		cp -f "$WIFI_BIN" "$STAGE/wifi/bin/wpa_supplicant"
		echo "    wpa_supplicant: $WIFI_BIN"
	else
		echo "warning: no rebuilt wpa_supplicant found; keeping base one" >&2
	fi
fi

# Ownership and modes of the known-good 2026-12-20 image.
echo "==> ownership/modes"
find "$STAGE" -type d -exec chmod 0755 {} +
find "$STAGE/audio" "$STAGE/gpu" "$STAGE/wifi" -type f -exec chmod 0755 {} +
chmod 0775 "$STAGE/kexec/Image" 2>/dev/null || true
chmod 0664 "$STAGE/kexec/ramdisk.cpio.zst" "$STAGE/kexec/cmdline" \
	"$STAGE/kexec/SHA256SUMS" 2>/dev/null || true
chmod 0755 "$STAGE/kexec/af_key.ko" "$STAGE/kexec/kexec" 2>/dev/null || true
chown -R 0:0 "$STAGE"

# SELinux label on every inode in the staging tree.  security.* needs root.
echo "==> SELinux labels"
python3 - "$STAGE" "$LABEL" <<'PY'
import os, sys
root, label = sys.argv[1], sys.argv[2].encode() + b'\0'
for dp, dn, fn in os.walk(root):
    for p in [dp] + [os.path.join(dp, f) for f in fn]:
        os.setxattr(p, 'security.selinux', label, follow_symlinks=False)
PY

echo "==> mke2fs (legacy-compatible features only)"
OUT="$OUTDIR/cust.img"
rm -f "$OUT"
truncate -s "$SIZE" "$OUT"
# 64bit/metadata_csum/metadata_csum_seed/orphan_file are rejected by the
# old recovery kernel; keep the feature set of the known-good image.
"$MKE2FS" -t ext4 -F -q -b 4096 -I 256 -L cust \
	-O '^metadata_csum,^metadata_csum_seed,^64bit,^orphan_file' \
	-d "$STAGE" "$OUT"
# /lost+found is created by mke2fs itself, after -d copied the tree; label it.
"$DEBUGFS" -w -R "ea_set /lost+found security.selinux $LABEL\\000" "$OUT" >/dev/null 2>&1

echo "==> e2fsck"
"$E2FSCK" -fn "$OUT" >/dev/null

echo "==> sparse + round-trip check"
SPARSE="$OUTDIR/cust.sparse.img"
"$IMG2SIMG" "$OUT" "$SPARSE"
"$SIMG2IMG" "$SPARSE" "$WORK/roundtrip.img"
cmp "$OUT" "$WORK/roundtrip.img"

echo "==> done"
sha256sum "$OUT" "$SPARSE"
ls -l "$OUT" "$SPARSE"
