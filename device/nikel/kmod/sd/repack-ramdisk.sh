#!/bin/sh
# Repack the current kexec ramdisk with the nikel SD-card modules.
# p21 is not touched; the result is written to /cust/kexec on p26.
#
# usage: repack-ramdisk.sh BASE_RD OUT_RD
#   modules are taken from this directory:
#     nikel_sd_vmmc.ko   global "vmmc" regulator (MT6351 VMCH)
#     nikel_sd_clk.ko    optional 182 MHz msdc1 source (remove the rc line)
#     nikel_sd_gpio.ko   vendor pinctrl gpio_chip + msdc1 clock aliases
set -eu

[ $# -eq 2 ] || { echo "usage: $0 BASE_RD OUT_RD" >&2; exit 2; }
BASE_RD=$1
OUT=$2
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

TMP=$(mktemp -d /tmp/opencode/sd-rd.XXXXXX)
trap 'rm -rf "$TMP"' EXIT

zstd -dc "$BASE_RD" | (cd "$TMP" && cpio -idm --quiet)

for m in nikel_sd_vmmc.ko nikel_sd_clk.ko nikel_sd_gpio.ko; do
	install -m 0644 "$HERE/$m" "$TMP/lib/modules/$m"
	install -m 0644 "$HERE/$m" "$TMP/vendor-ramdisk/lib/modules/$m"
done

cat > "$TMP/vendor-ramdisk/etc/init/nikel-sd-gpio.rc" <<'EOF'
# nikel SD card:
#  - nikel_sd_vmmc registers the MT6351 VMCH rail as a global "vmmc"
#    regulator (the live DT has no vmmc-supply phandle).  Kept separate
#    from mt6351-usb.ko so the USB rails are untouched.
#  - nikel_sd_clk is the optional clock contingency: it switches
#    msdc30_1_sel from the live 768 MHz to syspll2_d2 (182 MHz), matching
#    the vendor clk_src=2 (~200/192 MHz) range.  Remove this insmod line to
#    roll back to the live clock (the source is only used by msdc1).
#  - nikel_sd_gpio provides the vendor pinctrl gpio_chip (phandle 0x0a)
#    that cd-gpios points at, and the msdc1 "source"/"hclk" clock aliases.
# The clk module must run before gpio, because gpio retriggers the msdc1
# probe and mtk-sd samples src_clk_freq at probe time.  msdc1 stays on the
# deferred list until the gpio_chip exists.
on init
    insmod /vendor/lib/modules/nikel_sd_vmmc.ko
    insmod /vendor/lib/modules/nikel_sd_clk.ko
    insmod /vendor/lib/modules/nikel_sd_gpio.ko
EOF
chmod 0644 "$TMP/vendor-ramdisk/etc/init/nikel-sd-gpio.rc"

chmod -R go-w "$TMP"
find "$TMP" -exec touch -h -d "2026-12-12 00:00:00 UTC" {} +

( cd "$TMP" && find . -print | cpio -o -H newc --owner=0:0 2>/dev/null \
	| zstd -19 -q -c > "$OUT" )
zstd -t "$OUT" >/dev/null

echo "wrote $OUT: $(stat -c %s "$OUT") bytes, sha $(sha256sum "$OUT" | awk '{print $1}')"
