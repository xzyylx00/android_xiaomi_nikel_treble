#!/bin/bash
# Build the minimal non-GKI Linux 6.6 recovery kernel and its small module set.
set -euo pipefail
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REC=$(CDPATH= cd -- "$HERE/.." && pwd)
ROOT=$(CDPATH= cd -- "$REC/.." && pwd)
KSRC="$ROOT/gki"
OUT="$REC/build/kernel"
export PATH="$HOME/toolchain/clang-prebuilt/clang-r510928/bin:$PATH"
JOBS=${JOBS:-4}

"$HERE/prepare-recovery-kernel.sh"
make -C "$KSRC" O="$OUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 -j"$JOBS" Image.gz modules
make -C "$KSRC" O="$OUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$REC/kmod-src" -j"$JOBS" modules
mkdir -p "$REC/out/modules"
cp "$REC/kmod-src/"*.ko "$REC/out/modules/"
cp "$OUT/drivers/regulator/mt6351-usb.ko" "$REC/out/modules/" 2>/dev/null || true
cp "$OUT/drivers/soc/mediatek/mtk-pmic-wrap.ko" "$REC/out/modules/" 2>/dev/null || true
cp "$OUT/drivers/phy/mediatek/phy-mtk-tphy.ko" "$REC/out/modules/" 2>/dev/null || true
cp "$OUT/drivers/usb/mtu3/mtu3.ko" "$REC/out/modules/" 2>/dev/null || true
cp "$OUT/drivers/power/supply/cw2015_battery.ko" "$REC/out/modules/" 2>/dev/null || true
echo "kernel: $(stat -c %s "$OUT/arch/arm64/boot/Image.gz") bytes (Image.gz)"
