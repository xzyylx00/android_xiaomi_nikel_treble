#!/bin/sh
# Build the p21 live DT used by the codec stage.  Host-only.
#
# Base: the proven v3-pd DT (stock hybrid DT + camera nodes + boot-safe
# audio nodes).  Deltas: nikel-codec.dtsi only.
#
# Output: device/nikel/live-codec.dtb
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
DTS="$ROOT/device/nikel/live-codec.dts"
OUT="$ROOT/device/nikel/live-codec.dtb"
PRE="$ROOT/device/nikel/live-codec.pre.dts"

[ -f "$ROOT/port/power/live-hybrid-mmc-connectivity-mt6351.dts" ] || {
	echo "missing live connectivity DTS source" >&2
	exit 1
}
[ -f "$ROOT/port/camera/kexec/dtb/camera-nodes.dtsi" ] || {
	echo "missing camera-nodes.dtsi" >&2
	exit 1
}
[ -f "$ROOT/device/nikel/audio-mt6797-v3.dtsi" ] || {
	echo "missing audio-mt6797-v3.dtsi" >&2
	exit 1
}

CPP="cpp -nostdinc \
	-I $ROOT/port/power/linux-mt6351/include \
	-I $ROOT/port/power/linux-mt6351/arch/arm64/boot/dts \
	-I $ROOT/port/camera \
	-undef -D__DTS__ -x assembler-with-cpp"

# -DNIKEL_AUDIO_PD matches the installed v3-pd p21 DT: AUDIO domain 4
# under the existing gpu_power provider.
# shellcheck disable=SC2086
$CPP -DNIKEL_AUDIO_PD "$DTS" -o "$PRE"

# The live DTB carries the device serial in /chosen/bootargs and
# /firmware/android/serialno.  Strip it, exactly like the v3 build.
sed -i -e 's/ androidboot\.serialno=[^ "]*//g' \
       -e 's/\(serialno = "\)[^"]*"/\1"/g' "$PRE"

dtc -I dts -O dtb -o "$OUT" "$PRE"
# /chosen/atag,cmdline is a legacy vendor ATAG blob; 6.6 ignores it.
fdtput -d "$OUT" /chosen atag,cmdline

echo "live codec DTB: $(sha256sum "$OUT" | awk '{print $1}') ($(stat -c %s "$OUT") B)"
