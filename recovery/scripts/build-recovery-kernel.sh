#!/bin/bash
# Build the minimal non-GKI Linux 6.6 recovery kernel and its small module set.
set -euo pipefail
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REC=$(CDPATH= cd -- "$HERE/.." && pwd)
ROOT=$(CDPATH= cd -- "$REC/.." && pwd)
# Parameterised so the minimal recovery kernel can be built from a different
# source tree/output dir.  Defaults: gki-665/ (6.6.165) when present, else gki/;
# output recovery/build/kernel, modules recovery/out/modules:
#   KSRC=$ROOT/gki-665 KOUT=$REC/build/kernel-665 \
#   KMODSRC=$ROOT/.tmp-665/rec-kmod-src MODOUT=$ROOT/.tmp-665/rec-modules \
#   CFG=$REC/build/kernel-665/nikel_recovery.config \
#   ./recovery/scripts/build-recovery-kernel.sh
# Default to the current 6.6.165 tree when it exists; gki/ (6.6.144)
# remains the fallback and can still be selected with KSRC=$ROOT/gki.
if [ -z "${KSRC:-}" ]; then
	if [ -f "$ROOT/gki-665/Makefile" ]; then KSRC="$ROOT/gki-665"; else KSRC="$ROOT/gki"; fi
fi
OUT="${KOUT:-$REC/build/kernel}"
KMODSRC="${KMODSRC:-$REC/kmod}"
MODOUT="${MODOUT:-$REC/out/modules}"
# Same rule as prepare-recovery-kernel.sh: a custom KOUT never overwrites the
# checked-in recovery/configs/nikel_recovery.config.
if [ -z "${CFG:-}" ]; then
	CFG="$REC/configs/nikel_recovery.config"
	[ "$OUT" = "$REC/build/kernel" ] || CFG="$OUT/nikel_recovery.config"
fi
export PATH="$HOME/toolchain/clang-prebuilt/clang-r510928/bin:$PATH"
JOBS=${JOBS:-4}

KSRC="$KSRC" KOUT="$OUT" CFG="$CFG" "$HERE/prepare-recovery-kernel.sh"
make -C "$KSRC" O="$OUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 -j"$JOBS" Image.gz modules
make -C "$KSRC" O="$OUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$KMODSRC" -j"$JOBS" modules
mkdir -p "$MODOUT"
cp "$KMODSRC/"*.ko "$MODOUT/"
cp "$OUT/drivers/regulator/mt6351-usb.ko" "$MODOUT/" 2>/dev/null || true
cp "$OUT/drivers/soc/mediatek/mtk-pmic-wrap.ko" "$MODOUT/" 2>/dev/null || true
cp "$OUT/drivers/phy/mediatek/phy-mtk-tphy.ko" "$MODOUT/" 2>/dev/null || true
cp "$OUT/drivers/usb/mtu3/mtu3.ko" "$MODOUT/" 2>/dev/null || true
cp "$OUT/drivers/power/supply/cw2015_battery.ko" "$MODOUT/" 2>/dev/null || true
echo "kernel: $(stat -c %s "$OUT/arch/arm64/boot/Image.gz") bytes (Image.gz)"
