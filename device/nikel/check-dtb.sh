#!/bin/sh
# Host-only validation of the merged camera DTB.  No device access.
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../../../.." && pwd)
DTB="${DTB:-$ROOT/port/camera/kexec/dtb/camera-live-connectivity.dtb}"
LIVE="$ROOT/port/power/kbuild-mt6351/live-hybrid-mmc-connectivity-mt6351.dtb"
[ -f "$DTB" ] || { echo "missing $DTB" >&2; exit 1; }

fdtget -t s "$DTB" /soc/seninf@1a040000 compatible | grep -qx 'mediatek,mt6797-seninf'
[ "$(fdtget -t x "$DTB" /soc '#address-cells')" = "1" ]
[ "$(fdtget -t x "$DTB" /soc '#size-cells')" = "1" ]
# 6 ranges x (1 address + 1 size) = 12 cells; the old 24-cell form made the
# kernel parse address 0x0/size 0x1a040000 and fail with -EBUSY.
[ "$(fdtget -t x "$DTB" /soc/seninf@1a040000 reg | wc -w)" = "12" ]
[ "$(fdtget -t x "$DTB" /soc/seninf@1a040000 reg | awk '{print $1, $2}')" = "1a040000 8000" ]
# Level-low camera IRQs go through the MT6797 sysirq (phandle 0x2b).
[ "$(fdtget -t x "$DTB" /soc/seninf@1a040000 interrupt-parent)" = "2b" ]
[ "$(fdtget -t x "$DTB" /soc/seninf@1a040000 interrupts | wc -w)" = "24" ]
[ "$(fdtget -t s "$DTB" /soc/seninf@1a040000 interrupt-names)" = \
  "camsv0 camsv1 camsv2 camsv3 camsv4 camsv5 cam-a dip" ]
# 6.6 mt6797-pinctrl has no bias_set_combo; bias-disable makes the whole
# state fail.  The camera states must contain only pinmux.
for p in /soc/pinctrl-mainline@10005000/flash-pins/pins-enable \
	 /soc/pinctrl-mainline@10005000/cam-rear-pins/pins-ctrl \
	 /soc/pinctrl-mainline@10005000/cam-rear-pins/pins-mclk \
	 /soc/pinctrl-mainline@10005000/cam-front-pins/pins-ctrl \
	 /soc/pinctrl-mainline@10005000/cam-front-pins/pins-mclk \
	 /soc/pinctrl-mainline@10005000/cam-rear-avdd-pins/pins-enable; do
	fdtget -p "$DTB" "$p" | grep -qx pinmux || {
		echo "missing pinmux on $p" >&2
		exit 1
	}
	if fdtget -p "$DTB" "$p" | grep -qx 'bias-disable'; then
		echo "unsupported bias-disable on $p" >&2
		exit 1
	fi
done

# The sensor/lens/EEPROM/flash drivers do not use IRQs; do not route them
# through the wrong controller.
for p in /soc/i2c@11013000/camera@2d /soc/i2c@11014000/camera@10 \
	 /soc/i2c@11013000/lens@c /soc/i2c@11013000/eeprom@58 \
	 /soc/i2c@11007000/strobe_main@63; do
	if fdtget -t x "$DTB" "$p" interrupts >/dev/null 2>&1; then
		echo "unexpected interrupts on $p" >&2
		exit 1
	fi
done
fdtget -t s "$DTB" /soc/camsys_config@1a000000 compatible | grep -qx 'mediatek,mt6797-camsys'
[ "$(fdtget -t x "$DTB" /soc/camsys_config@1a000000 '#clock-cells')" = "1" ]
fdtget -t s "$DTB" /soc/i2c@11013000/camera@2d compatible | grep -qx 'samsung,s5k3l8'
fdtget -t s "$DTB" /soc/i2c@11014000/camera@10 compatible | grep -qx 'samsung,s5k5e8'
fdtget -t s "$DTB" /soc/i2c@11013000/lens@c compatible | grep -qx 'dongwoon,dw9719'
fdtget -t s "$DTB" /soc/i2c@11007000/strobe_main@63 compatible | grep -qx 'ti,lm3643'
fdtget -t s "$DTB" /soc/i2c@11013000/eeprom@58 compatible | grep -qx 'atmel,24c32'
fdtget -t s "$DTB" /soc/pinctrl-mainline@10005000 compatible | grep -qx 'mediatek,mt6797-pinctrl'
[ "$(fdtget -t x "$DTB" /soc/pinctrl-mainline@10005000 '#gpio-cells')" = "2" ]
PIO_PHANDLE=$(fdtget -t x "$DTB" /soc/pinctrl-mainline@10005000 phandle)
[ "$(fdtget -t x "$DTB" /soc/pinctrl-mainline@10005000 gpio-ranges)" = \
  "$PIO_PHANDLE 0 0 106" ] || {
	echo "gpio-ranges does not map all 262 pins" >&2
	exit 1
}

# Board-level camera regulators that are not PMIC rails
for r in regulator-cam-af regulator-cam-rear-avdd; do
	fdtget -t s "$DTB" "/$r" compatible | grep -qx 'regulator-fixed'
done

# Real MT6351 camera rails: the built-in mt6351-regulator driver only
# registers a rail whose child node exists under the PMIC's regulators node.
PMIC_REG=/soc/pwrap@1000d000/pmic/regulators
for r in vcama vcamd vcamio vgp3; do
	fdtget -t s "$DTB" "$PMIC_REG/$r" regulator-name >/dev/null
done
VCAMIO_PH=$(fdtget -t x "$DTB" "$PMIC_REG/vcamio" phandle)
VCAMD_PH=$(fdtget -t x "$DTB" "$PMIC_REG/vcamd" phandle)
VCAMA_PH=$(fdtget -t x "$DTB" "$PMIC_REG/vcama" phandle)
VGP3_PH=$(fdtget -t x "$DTB" "$PMIC_REG/vgp3" phandle)
[ "$(fdtget -t x "$DTB" /soc/i2c@11013000/camera@2d dovdd-supply)" = "$VCAMIO_PH" ]
[ "$(fdtget -t x "$DTB" /soc/i2c@11013000/camera@2d dvdd-supply)" = "$VCAMD_PH" ]
[ "$(fdtget -t x "$DTB" /soc/i2c@11014000/camera@10 dovdd-supply)" = "$VCAMIO_PH" ]
[ "$(fdtget -t x "$DTB" /soc/i2c@11014000/camera@10 avdd-supply)" = "$VCAMA_PH" ]
[ "$(fdtget -t x "$DTB" /soc/i2c@11014000/camera@10 dvdd-supply)" = "$VGP3_PH" ]

# base connectivity nodes must still be there
fdtget -l "$DTB" /soc | grep -qx 'i2c@11007000'
[ "$(sha256sum "$LIVE" | awk '{print $1}')" = \
  "06fdacbeee749b9ff86d63585f590be2da01135812f5ded26763f116d27c5081" ]

echo "camera DTB nodes: OK"
echo "live connectivity DTB sha: $(sha256sum "$LIVE" | awk '{print $1}')"
echo "camera DTB sha: $(sha256sum "$DTB" | awk '{print $1}')"
