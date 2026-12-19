#!/bin/bash
# Assemble a slim recovery ramdisk for nikel from the device's TWRP ramdisk
# (init, busybox, Android 6 adbd) plus Skyward and the minimal runtime files.
set -euo pipefail
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REC=$(CDPATH= cd -- "$HERE/.." && pwd)
ROOT=$(CDPATH= cd -- "$REC/.." && pwd)
SKY=${1:-$REC/skyward/target-static23/aarch64-linux-android/release/skyward}
SYSINIT=${2:-$REC/skyward/target-static23/aarch64-linux-android/release/system-init}
OUT=${3:-$REC/out/ramdisk-nikel.cpio.gz}
TWRP_IMAGE=${TWRP_IMAGE:-$ROOT/backup/recovery-current-p1.img}
WORK="$REC/work/ramdisk-root"
TMP="$REC/work/twrp-extract"
rm -rf "$WORK" "$TMP"
mkdir -p "$WORK" "$TMP"

# Extract the TWRP recovery ramdisk (Android boot image v0, gzip cpio).
python3 - "$TWRP_IMAGE" "$TMP/ramdisk.cpio" <<'PY'
import gzip, struct, sys
d = open(sys.argv[1], 'rb').read()
page = struct.unpack_from('<I', d, 36)[0]
ks = struct.unpack_from('<I', d, 8)[0]
rs = struct.unpack_from('<I', d, 16)[0]
off = page + ((ks + page - 1) // page) * page
rd = d[off:off + rs]
open(sys.argv[2], 'wb').write(gzip.decompress(rd))
PY
mkdir -p "$TMP/root"
( cd "$TMP/root" && cpio -idmu --quiet < "$TMP/ramdisk.cpio" 2>/dev/null )

# Static Android 6 init, property service, ueventd and adbd from TWRP.
cp -a "$TMP/root/init" "$WORK/init"
cp -a "$TMP/root/default.prop" "$WORK/default.prop"
[ -f "$TMP/root/ueventd.rc" ] && cp -a "$TMP/root/ueventd.rc" "$WORK/ueventd.rc"
for f in sepolicy file_contexts property_contexts service_contexts seapp_contexts selinux_version; do
  [ -f "$TMP/root/$f" ] && cp -a "$TMP/root/$f" "$WORK/$f"
done
mkdir -p "$WORK/etc" "$WORK/sbin"
cp -a "$TMP/root/etc/mke2fs.conf" "$WORK/etc/mke2fs.conf"
cp -a "$TMP/root/sbin/busybox" "$WORK/sbin/busybox"
# Keep the busybox applet links, not TWRP's extractor blobs.
for l in "$TMP/root/sbin/"*; do
  [ -L "$l" ] && cp -a "$l" "$WORK/sbin/"
done
xz -dc "$TMP/root/sbin/sbin.t" | tar -x -C "$WORK/sbin" adbd
ln -sf ../init "$WORK/sbin/ueventd"
install -m 0755 "$REC/out/nikel-bringup" "$WORK/sbin/nikel-bringup"
install -m 0755 "$REC/init/adbd.sh" "$WORK/sbin/adbd.sh"
install -m 0755 "$REC/init/usb-config.sh" "$WORK/sbin/usb-config.sh"

# Skyward's layout.
mkdir -p "$WORK"/{dev,proc,sys,tmp,system/bin,vendor/etc,skyward,lib/modules,mnt,metadata,data,cache,boot,recovery}
install -m 0755 "$SKY" "$WORK/system/bin/recovery"
install -m 0755 "$SYSINIT" "$WORK/skyward/system-init"
install -m 0644 "$REC/skyward/devices/nikel.toml" "$WORK/skyward/device.toml"
install -m 0644 "$REC/assets/MiSansVF-cjk-ascii.ttf" "$WORK/skyward/MiSansVF.ttf"
install -m 0644 "$REC/skyward/resources/fonts/KirkMono-Regular.ttf" "$WORK/skyward/KirkMono-Regular.ttf"
install -m 0644 "$REC/skyward/resources/fonts/KirkMono-OFL.txt" "$WORK/skyward/KirkMono-OFL.txt"
install -m 0644 "$REC/assets/fstab.nikel" "$WORK/vendor/etc/fstab.nikel"
install -m 0644 "$REC/init/init.rc" "$WORK/init.rc"
install -m 0644 "$REC/init/init.recovery.usb.rc" "$WORK/init.recovery.usb.rc"

# Commands Skyward and its install scripts expect at /system/bin.
for name in recovery; do :; done
for cmd in 7za avbctl resetprop unzip zstd; do ln -sf recovery "$WORK/system/bin/$cmd"; done
for cmd in sh ash mount umount mke2fs losetup dd mkdir rm chmod chown ln sync cat grep \
           sleep mknod touch find df stat readlink date cp mv id basename dirname printf \
           echo test '[' true false kill ps insmod rmmod modprobe; do
  ln -sf /sbin/busybox "$WORK/system/bin/$cmd"
done

# Optional recovery kernel modules (touch, keys, charger, ...).
if compgen -G "$REC/out/modules/*.ko" >/dev/null; then
  cp "$REC/out/modules/"*.ko "$WORK/lib/modules/"
fi

# Default properties for recovery root adb.
grep -q '^ro.adb.secure=' "$WORK/default.prop" || echo 'ro.adb.secure=0' >> "$WORK/default.prop"

chmod -R go-w "$WORK"
chmod 0755 "$WORK/init" "$WORK/sbin/busybox" "$WORK/sbin/adbd" "$WORK/system/bin/recovery"
rm -f "$OUT"
( cd "$WORK" && find . -print | cpio -o -H newc --owner=0:0 2>/dev/null | gzip -9 > "$OUT" )
echo "wrote $OUT: $(stat -c %s "$OUT") bytes"
