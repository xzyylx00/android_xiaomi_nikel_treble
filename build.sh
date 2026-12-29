#!/bin/bash
# Build the nikel first-stage GKI 6.6 images.
#
# WARNING: the initramfs assembled at the end of this script is the probe
# ramdisk, NOT the p26 userspace.  It currently lacks the camera HAL,
# wpa_supplicant, the vendor WMT/STP stack, zram and nvram scripts.
# p26 payloads for the codec stage MUST be assembled with
#   handoff/2026-12-13-codec/p26c/assemble-ramdisk.sh
# See handoff/2026-12-13-codec/source/gki-ramdisk-regression.md.
#
#   out/boot-ramlog.img      stable hybrid DTB, persistent pstore log
#   out/boot-ramlog-mmc.img  same + corrected MSDC0 clock bindings
set -e
ROOT="$(cd "$(dirname "$0")" && pwd)"
export PATH="$ROOT/../toolchain/clang-prebuilt/clang-r510928/bin:$PATH"
CC="clang --target=aarch64-linux-gnu -Os -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -static -Wl,-e,_start"

cd "$ROOT"

# Keep the kernel tree's copy of the defconfig in sync (this bit us once: the
# tree copy had silently lost all MMC options).
cp device/nikel/nikel_defconfig gki/arch/arm64/configs/nikel_defconfig

make -C gki O="$ROOT/out-tiny" ARCH=arm64 LLVM=1 LLVM_IAS=1 nikel_defconfig
make -C gki O="$ROOT/out-tiny" ARCH=arm64 LLVM=1 LLVM_IAS=1 -j"$(nproc)" Image.gz

# device modules live in the ramdisk (this device has no vendor partition)
make -C gki O="$ROOT/out-tiny" ARCH=arm64 LLVM=1 LLVM_IAS=1 -j"$(nproc)" modules
make -C gki O="$ROOT/out-tiny" ARCH=arm64 LLVM=1 LLVM_IAS=1 \
	M="$ROOT/device/nikel/kmod" modules
# MT6797 video codec stack: vendor M4U + ION + /dev/Vcodec
for d in m4u ion vcodec; do
	[ -d "$ROOT/device/nikel/kmod/$d" ] || continue
	make -C gki O="$ROOT/out-tiny" ARCH=arm64 LLVM=1 LLVM_IAS=1 \
		M="$ROOT/device/nikel/kmod/$d" modules
done

# probe initramfs
mkdir -p device/nikel/initramfs-probe/dev device/nikel/initramfs-probe/proc \
	device/nikel/initramfs-probe/sys device/nikel/initramfs-probe/lib/modules
cp device/nikel/kmod/nikel_vproc.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_touch.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_charger.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_alsps.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_keypad.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_pwrkey.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_leds.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_backlight.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_flashlight.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_vibrator.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_irtx.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_consys_stp.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_stpbt.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_consys.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_btif.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_stp_bt.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/nikel_wmt.ko device/nikel/initramfs-probe/lib/modules/
cp device/nikel/kmod/m4u/nikel_m4u_codec.ko device/nikel/initramfs-probe/lib/modules/ 2>/dev/null || true
cp device/nikel/kmod/ion/nikel_ion.ko device/nikel/initramfs-probe/lib/modules/ 2>/dev/null || true
cp device/nikel/kmod/vcodec/nikel_vcodec.ko device/nikel/initramfs-probe/lib/modules/ 2>/dev/null || true
cp out-tiny/drivers/iio/imu/bmi160/bmi160_core.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/iio/imu/bmi160/bmi160_i2c.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/iio/pressure/bmp280.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/iio/pressure/bmp280-i2c.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/iio/magnetometer/yamaha-yas530.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/power/supply/cw2015_battery.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/phy/mediatek/phy-mtk-tphy.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/usb/mtu3/mtu3.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/soc/mediatek/mtk-pmic-wrap.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/net/bluetooth/bluetooth.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/net/wireless/cfg80211.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/net/mac80211/mac80211.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/regulator/mt6351-usb.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/gpu/drm/drm.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/gpu/drm/scheduler/gpu-sched.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/gpu/drm/drm_shmem_helper.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/clk/mediatek/clk-mt6797-mfg.ko \
	device/nikel/initramfs-probe/lib/modules/
cp out-tiny/drivers/gpu/drm/panfrost/panfrost.ko \
	device/nikel/initramfs-probe/lib/modules/

# The kernel is built with CONFIG_DEBUG_INFO=y (required: DEBUG_INFO_BTF_MODULES
# adds fields to struct module, so the runtime layout must match the prebuilt
# /cust modules). Strip only the DWARF from the ramdisk modules: unstripped they
# inflate the initramfs from ~9 MB to ~50 MB.  --strip-debug keeps .symtab,
# __versions and .BTF, so modversions/BTF are unaffected.
find device/nikel/initramfs-probe/lib/modules -name '*.ko' \
	-exec llvm-strip --strip-debug {} +

# GSI vendor tree: all vendor drivers/HALs/firmware/VINTF live in the ramdisk
rm -rf device/nikel/initramfs-probe/vendor-ramdisk
mkdir -p device/nikel/vendor-ramdisk/firmware/mediatek/mt6797
cp -f device/nikel/vendor-ramdisk/firmware/ROMv3_patch_1_0_hdr.bin \
	device/nikel/vendor-ramdisk/firmware/mediatek/mt6797/ 2>/dev/null || true
cp -f device/nikel/vendor-ramdisk/firmware/ROMv3_patch_1_1_hdr.bin \
	device/nikel/vendor-ramdisk/firmware/mediatek/mt6797/ 2>/dev/null || true
cp -a device/nikel/vendor-ramdisk device/nikel/initramfs-probe/vendor-ramdisk
cp device/nikel/initramfs-probe/lib/modules/*.ko \
	device/nikel/initramfs-probe/vendor-ramdisk/lib/modules/

$CC -o device/nikel/initramfs-probe/init device/nikel/init-probe.c
# init refuses rc files that are group/other writable or not owned by root
# ("Skipping insecure file"), so normalise the initramfs ownership/modes.
chmod -R go-w device/nikel/initramfs-probe device/nikel/vendor-ramdisk
(cd device/nikel/initramfs-probe && find . -print | cpio -o -H newc --owner=0:0 2>/dev/null \
	| gzip -9 > ../ramdisk-probe.cpio.gz)

# DTBs
# Historical bring-up DTBs (archived, clearly named; NOT the live p21 DT).
dtc -I dts -O dtb -o device/nikel/dts/legacy/bringup-hybrid-codec-noseninf.dtb \
	device/nikel/dts/legacy/bringup-hybrid-codec-noseninf.dts
dtc -I dts -O dtb -o device/nikel/dts/legacy/bringup-mmc-nocodec-noseninf.dtb \
	device/nikel/dts/legacy/bringup-mmc-nocodec-noseninf.dts

python3 device/nikel/pack_boot.py \
	out-tiny/arch/arm64/boot/Image.gz \
	device/nikel/dts/legacy/bringup-hybrid-codec-noseninf.dtb \
	out/boot-ramlog.img \
	device/nikel/ramdisk-probe.cpio.gz

python3 device/nikel/pack_boot.py \
	out-tiny/arch/arm64/boot/Image.gz \
	device/nikel/dts/legacy/bringup-mmc-nocodec-noseninf.dtb \
	out/boot-ramlog-mmc.img \
	device/nikel/ramdisk-probe.cpio.gz

ls -l out/boot-ramlog.img out/boot-ramlog-mmc.img
