#!/bin/bash
# Build a minimal, non-GKI Linux 6.6 recovery kernel configuration for nikel.
# Source tree is read-only: all outputs and the resolved .config live under
# recovery/.  The outer ~/nikel-gki source tree is never modified.
set -euo pipefail
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REC=$(CDPATH= cd -- "$HERE/.." && pwd)
ROOT=$(CDPATH= cd -- "$REC/.." && pwd)
# KSRC: kernel source tree (default: workspace gki-665/, else gki/).
# KOUT: kernel build output dir (default: recovery/build/kernel).
# CFG:  resolved recovery config path (default: recovery/configs/nikel_recovery.config).
# Override these to build a minimal recovery kernel from another tree without
# touching the checked-in config or the default build directory, e.g.
#   KSRC=$ROOT/gki-665 KOUT=$REC/build/kernel-665 \
#   CFG=$REC/build/kernel-665/nikel_recovery.config \
#   ./recovery/scripts/prepare-recovery-kernel.sh
# Default to the current 6.6.165 tree when it exists; gki/ (6.6.144)
# remains the fallback and can still be selected with KSRC=$ROOT/gki.
if [ -z "${KSRC:-}" ]; then
	if [ -f "$ROOT/gki-665/Makefile" ]; then KSRC="$ROOT/gki-665"; else KSRC="$ROOT/gki"; fi
fi
OUT="${KOUT:-$REC/build/kernel}"
# Keep the checked-in config safe: only the default output dir writes back to
# recovery/configs/nikel_recovery.config; a custom KOUT keeps its own config.
if [ -z "${CFG:-}" ]; then
	CFG="$REC/configs/nikel_recovery.config"
	[ "$OUT" = "$REC/build/kernel" ] || CFG="$OUT/nikel_recovery.config"
fi
SC="$KSRC/scripts/config"

mkdir -p "$REC/configs" "$OUT"
cp "$ROOT/device/nikel/nikel_defconfig" "$CFG"
sc() { "$SC" --file "$CFG" "$@"; }
disable_prefix() {
  local prefix=$1
  local args=()
  while read -r opt; do
    [ -n "$opt" ] && args+=(-d "$opt")
  done < <(grep -oE "^CONFIG_${prefix}[A-Za-z0-9_]*" "$CFG" | sed 's/^CONFIG_//' | sort -u)
  [ "${#args[@]}" -eq 0 ] || sc "${args[@]}"
}

# --- no debug / introspection / GKI ABI machinery -------------------------
sc \
  -d DEBUG_INFO -d DEBUG_INFO_DWARF5 -d DEBUG_INFO_BTF -d DEBUG_INFO_BTF_MODULES \
  -d DEBUG_INFO_COMPRESSED_NONE -d GDB_SCRIPTS -d KALLSYMS -d KALLSYMS_ALL \
  -d FTRACE -d FUNCTION_TRACER -d DYNAMIC_FTRACE -d KPROBES -d UPROBES \
  -d PERF_EVENTS -d BPF -d BPF_SYSCALL -d BPF_JIT -d BPF_JIT_ALWAYS_ON \
  -d BPF_JIT_DEFAULT_ON -d BPF_EVENTS -d CGROUP_BPF -d BPF_LSM \
  -d MODVERSIONS -d MODULE_SIG -d MODULE_SIG_ALL -d MODULE_SIG_FORCE \
  -d MODULE_COMPRESS -d MODULE_COMPRESS_GZIP -d MODULE_COMPRESS_XZ -d MODULE_COMPRESS_ZSTD \
  -d KEXEC -d KEXEC_FILE -d CRASH_DUMP -d HIBERNATION -d SUSPEND -d PM_SLEEP \
  -d PSTORE -d PSTORE_RAM -d PSTORE_CONSOLE -d PSTORE_PMSG -d DEBUG_FS \
  -d MAGIC_SYSRQ -d KGDB -d PROC_KCORE -d SECURITY -d SECURITY_SELINUX \
  -d SECURITY_SELINUX_DEVELOP -d DEFAULT_SECURITY_SELINUX -d LSM \
  -d AUDIT -d AUDITSYSCALL -d COMPAT -d CPU_FREQ -d CPU_IDLE -d THERMAL \
  -d PM_DEVFREQ -d DEVFREQ -d HWMON -d CGROUPS -d NAMESPACES -d USER_NS \
  -d SECCOMP -d CHECKPOINT_RESTORE -d RANDOMIZE_BASE -d RELOCATABLE \
  -d ARM64_PTR_AUTH -d ARM64_BTI -d ARM64_MTE -d ARM64_SVE \
  -d KVM -d VIRTUALIZATION -d VHOST -d VHOST_NET -d VFIO -d F2FS_FS -d F2FS_FS_XATTR -d F2FS_FS_POSIX_ACL \
  -d MODULE_FORCE_LOAD -d MODULE_FORCE_UNLOAD -d MODULE_UNLOAD_TAINT_TRACKING \
  -d SWAP -d ZRAM -d ZSMALLOC -d CRYPTO_USER_API -d CRYPTO_USER_API_HASH \
  -d CRYPTO_USER_API_SKCIPHER -d CRYPTO_USER_API_RNG -d CRYPTO_USER_API_AEAD \
  -d CRYPTO_HW -d DMABUF_HEAPS -d DMA_SHARED_BUFFER -d IOMMU_SUPPORT \
  -d ARM_SMMU -d MTK_IOMMU -d M4U -d ION -d VCODEC -d MEDIATEK_GDMA \
  -d ANDROID_BINDERFS -d ANDROID_BINDER_IPC -d ANDROID_BINDER_DEVICES \
  -d ANDROID_BINDER_IPC_32BIT \
  -d CC_OPTIMIZE_FOR_PERFORMANCE -d CC_OPTIMIZE_FOR_PERFORMANCE_O3
sc --enable CC_OPTIMIZE_FOR_SIZE

# --- strip whole unused subsystems ----------------------------------------
for p in SND SOUND SOUNDWIRE DRM MEDIA VIDEO DVB IIO BT BLUETOOTH CFG80211 MAC80211 WLAN WIRELESS \
         NETFILTER NF_ NFT_ NET_SCHED NET_CLS NET_ACT XFRM INET IPV6 CAN NFC PHONET TIPC BRIDGE \
         VLAN BONDING RDS SCTP DCCP L2TP PPP HAMRADIO WAN 6LOWPAN IEEE802154 MAC802154 \
         INPUT HID USB MMC I2C POWER_SUPPLY REGULATOR LEDS PWM WATCHDOG SERIAL \
         COMMON_CLK PINCTRL GPIO MFD PHY QCOM BCM ROCKCHIP EXYNOS SUNXI MESON TEGRA IMX HISI \
         OMAP TI_ APPLE STAGING VIRTIO PCI SCSI ATA NVME MD BLK_DEV_DM DMA_SHARED_BUFFER \
         CRYPTO; do
  disable_prefix "$p"
done

# --- drivers the recovery actually needs (re-enable after the sweeps) -----
sc --enable INPUT --enable INPUT_EVDEV --enable INPUT_KEYBOARD
sc --enable MMC --enable MMC_BLOCK --enable MMC_MTK --set-val MMC_BLOCK_MINORS 32
sc --enable I2C --enable I2C_CHARDEV --enable I2C_SMBUS --enable I2C_MT65XX --enable I2C_GPIO
sc --enable POWER_SUPPLY
sc --enable REGULATOR --enable REGULATOR_FIXED_VOLTAGE --enable REGULATOR_GPIO \
   --enable REGULATOR_MT6351 --module REGULATOR_MT6351_USB
sc --enable LEDS_CLASS
sc --enable PWM --enable PWM_SYSFS
sc --enable WATCHDOG --enable WATCHDOG_CORE --enable MEDIATEK_WATCHDOG --enable WATCHDOG_HANDLE_BOOT_ENABLED
sc --enable USB_SUPPORT --enable USB_COMMON --enable USB_GADGET --enable USB_CONFIGFS --enable USB_CONFIGFS_F_FS \
   --enable USB_F_FS --module USB_MTU3 --enable USB_MTU3_GADGET --set-val USB_GADGET_VBUS_DRAW 500
sc --module PHY_MTK_TPHY
sc --enable SERIAL_8250 --enable SERIAL_8250_CONSOLE --enable SERIAL_8250_MT6577 \
   --enable SERIAL_8250_DMA --enable SERIAL_8250_DWLIB --enable SERIAL_CORE --enable SERIAL_CORE_CONSOLE \
   --enable SERIAL_OF_PLATFORM --enable SERIAL_EARLYCON --enable SERIAL_AMBA_PL011 --enable SERIAL_AMBA_PL011_CONSOLE
sc --enable DEVTMPFS --disable DEVTMPFS_MOUNT --enable TMPFS --enable PROC_FS --enable SYSFS
sc --enable BLK_DEV_INITRD --enable RD_GZIP --enable RD_XZ --enable RD_LZ4 --enable BINFMT_ELF --enable BINFMT_SCRIPT
sc --enable BLK_DEV_LOOP --set-val BLK_DEV_LOOP_MIN_COUNT 8
sc --enable FB --enable FB_SIMPLE --enable FB_SYS_FILLRECT --enable FB_SYS_COPYAREA --enable FB_SYS_IMAGEBLIT \
   --enable FB_SYS_FOPS --enable FB_SYSMEM_HELPERS --enable FB_SYSMEM_HELPERS_DEFERRED --enable FB_DEFERRED_IO
sc --enable VT --enable FRAMEBUFFER_CONSOLE --enable FRAMEBUFFER_CONSOLE_DETECT_PRIMARY
sc --enable DEVMEM --disable STRICT_DEVMEM --disable IO_STRICT_DEVMEM
sc --enable PSTORE --enable PSTORE_RAM --enable PSTORE_CONSOLE --enable PSTORE_PMSG \
   --set-val PSTORE_DEFAULT_KMSG_BYTES 262144
# Clocks and pin control for MT6797 only, plus the tiny GPIO/PHY/MFD core
# the recovery drivers need.
sc --enable COMMON_CLK --enable COMMON_CLK_MT6797 --enable COMMON_CLK_MT6797_MMSYS
sc --enable PINCTRL --enable PINCTRL_MTK --enable PINCTRL_MTK_V2 --enable PINCTRL_MTK_MOORE \
   --enable PINCTRL_MTK_PARIS --enable PINCTRL_MT6797
sc --enable GPIOLIB --enable GPIOLIB_IRQCHIP --enable GPIO_GENERIC
sc --enable MFD_CORE --enable MFD_MT6397
sc --module PHY_MTK_TPHY
sc --disable OVERLAY_FS --disable FS_ENCRYPTION --disable FS_VERITY --disable QUOTA \
   --disable NETWORK_FILESYSTEMS --disable NFS_FS --disable CIFS --enable FUSE_FS \
   --disable BTRFS_FS --disable XFS_FS --disable ISO9660_FS --disable UDF_FS --disable SQUASHFS
sc --enable NET --enable UNIX --enable INET
sc --enable INOTIFY_USER --enable EVENTFD --enable SIGNALFD --enable TIMERFD --enable EPOLL --enable FUTEX --enable MEMFD_CREATE
sc --enable EXT4_FS --enable VFAT_FS --enable FAT_FS --enable MSDOS_FS --enable EXFAT_FS
# Read EROFS system images in recovery, matching the main p30 kernel.
sc --enable EROFS_FS --enable EROFS_FS_XATTR --enable EROFS_FS_POSIX_ACL \
   --enable EROFS_FS_SECURITY --enable EROFS_FS_ZIP
sc --disable EXT4_FS_POSIX_ACL --disable EXT4_FS_SECURITY --disable QUOTA
sc --enable MTK_MMSYS --enable MTK_TIMER --enable MTK_CPUX_TIMER --enable MTK_SCPSYS_PM_DOMAINS \
   --module MTK_PMIC_WRAP --enable MTK_REGULATOR_COUPLER
sc --enable SMP --enable ARM64_VA_BITS_39 --disable ARM64_VA_BITS_48
sc --enable RELOCATABLE
sc --enable SUSPEND
sc --enable MODULES --enable MODULE_UNLOAD
sc --set-str LOCALVERSION "-nikel-recovery"
sc --enable CMDLINE_FORCE --disable CMDLINE_EXTEND --disable CMDLINE_FROM_BOOTLOADER

# Add ignore_loglevel so userspace kmsg (Skyward diagnostics) reaches the
# nikel pstore console zone regardless of console loglevel.
python3 - "$CFG" <<'PY'
import re,sys
p=sys.argv[1]; s=open(p).read()
m=re.search(r'^CONFIG_CMDLINE="(.*)"$', s, re.M)
if m and 'ignore_loglevel' not in m.group(1):
    s=s[:m.start()]+'CONFIG_CMDLINE="'+m.group(1)+' ignore_loglevel"'+s[m.end():]
    open(p,'w').write(s)
PY

# --- use the source tree read-only, outputs in recovery/build/kernel ------
cp "$CFG" "$OUT/.config"
make -C "$KSRC" O="$OUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 olddefconfig >/dev/null
python3 - "$CFG" "$OUT/.config" <<'PY'
import shutil,sys
# Keep the resolved configuration as the checked-in recovery config.
shutil.copyfile(sys.argv[2], sys.argv[1])
PY
echo "prepared $CFG"
