#!/bin/sh
# Build the v3 camera/audio DTB from the live connectivity DTS source plus
# the camera nodes and the boot-safe audio nodes.  Host-only.
#
# Outputs (under device/nikel/dtb/):
#   camera-live-connectivity-v3.dtb     boot-safe (no AUDIO power domain)
#   camera-live-connectivity-v3-pd.dtb  AUDIO domain 4 under &gpu_power,
#                                       only for a kernel with the
#                                       mtk-pm-domains genpd.name fix
set -eu

BASE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$BASE/../.." && pwd)
DTS="$BASE/camera-live-connectivity-v3.dts"

[ -f "$BASE/live-hybrid-mmc-connectivity-mt6351.dts" ] || {
	echo "missing live connectivity DTS source" >&2
	exit 1
}
[ -f "$BASE/audio-mt6797-v3.dtsi" ] || {
	echo "missing audio-mt6797-v3.dtsi" >&2
	exit 1
}

mkdir -p "$BASE/dtb"

CPP_BASE="cpp -nostdinc \
	-I $ROOT/gki/include \
	-I $ROOT/gki/arch/arm64/boot/dts \
	-I $BASE \
	-undef -D__DTS__ -x assembler-with-cpp"

build_one() {
	variant=$1
	out=$2
	extra=$3
	pre="$BASE/dtb/camera-live-connectivity-v3${variant:+-$variant}.pre.dts"
	log="$BASE/dtb/07-v3-${variant:-safe}-dtc.log"

	# shellcheck disable=SC2086
	$CPP_BASE $extra "$DTS" -o "$pre" \
		2> "$BASE/dtb/07-v3-${variant:-safe}-cpp.log"
	# The live DTB carries the device serial in /chosen/bootargs and
	# /firmware/android/serialno.  Strip it; the full kernel uses
	# CONFIG_CMDLINE_FORCE and Android gets its identity elsewhere.
	sed -i -e 's/ androidboot\.serialno=[^ "]*//g' \
	       -e 's/\(serialno = "\)[^"]*"/\1"/g' "$pre"
	dtc -I dts -O dtb -o "$out" "$pre" 2> "$log"
	# /chosen/atag,cmdline is a legacy vendor ATAG blob; 6.6 ignores it.
	fdtput -d "$out" /chosen atag,cmdline
}

SAFE="$BASE/dtb/camera-live-connectivity-v3.dtb"
PD="$BASE/dtb/camera-live-connectivity-v3-pd.dtb"

build_one "" "$SAFE" ""
build_one "pd" "$PD" "-DNIKEL_AUDIO_PD"

# Camera/connectivity checks, unchanged from v2 (if the helper is present).
[ -x "$BASE/check-dtb.sh" ] && DTB="$SAFE" "$BASE/check-dtb.sh"

# --- v3 safe: audio nodes present, no power-domain/syscon ---
AFE=/soc/mt6797-afe@11220000
fdtget -t s "$SAFE" "$AFE" compatible | grep -qx 'mediatek,mt6797-audio'
[ "$(fdtget -t x "$SAFE" "$AFE" reg | awk '{print $1, $2}')" = "11220000 1000" ]
[ "$(fdtget -t x "$SAFE" "$AFE" interrupt-parent)" = "2b" ] || {
	echo "v3 AFE interrupt-parent is not nikelsysirq" >&2; exit 1; }
[ "$(fdtget -t x "$SAFE" "$AFE" interrupts)" = "0 97 8" ] || {
	echo "v3 AFE interrupts is not <0 151 8>" >&2; exit 1; }
if fdtget -t x "$SAFE" "$AFE" power-domains >/dev/null 2>&1; then
	echo "v3 AFE must not carry power-domains" >&2; exit 1
fi
if fdtget -l "$SAFE" /soc | grep -qx 'syscon@10006000'; then
	echo "v3 must not add a second syscon@10006000" >&2; exit 1
fi
fdtget -t s "$SAFE" /soc/pwrap@1000d000/mt6351-sound compatible | \
	grep -qx 'mediatek,mt6351-sound'
fdtget -t s "$SAFE" /sound compatible | \
	grep -qx 'mediatek,mt6797-mt6351-sound'
# exactly one scpsys provider at 0x10006000 (the live one); the vendor
# sleep@10006000 node is inherited from v14 and is not a provider
n=$(fdtget -l "$SAFE" /soc | grep -c '^power-controller@10006000$' || true)
[ "$n" = "1" ] || { echo "expected one power-controller@10006000, found $n" >&2; exit 1; }

# --- v3-pd: domain 4 under the existing provider only ---
[ "$(fdtget -l "$PD" /soc/power-controller@10006000/power-controller | \
     grep -c 'power-domain@4' || true)" = "1" ] || {
	echo "v3-pd missing power-domain@4 under gpu_power" >&2; exit 1; }
if fdtget -l "$PD" /soc | grep -qx 'syscon@10006000'; then
	echo "v3-pd must not add a second syscon@10006000" >&2; exit 1
fi
[ "$(fdtget -t x "$PD" "$AFE" power-domains | awk '{print $2}')" = "4" ] || {
	echo "v3-pd AFE power-domain id is not 4" >&2; exit 1; }

echo "v3 safe DTB: $(sha256sum "$SAFE" | awk '{print $1}') ($(stat -c %s "$SAFE") B)"
echo "v3-pd DTB:   $(sha256sum "$PD" | awk '{print $1}') ($(stat -c %s "$PD") B)"
