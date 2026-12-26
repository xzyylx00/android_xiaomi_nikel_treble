#!/bin/bash
# Complete first-stage build for Skyward on nikel.
set -euo pipefail
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REC=$(CDPATH= cd -- "$HERE/.." && pwd)
ROOT=$(CDPATH= cd -- "$REC/.." && pwd)
CLANG="$HOME/toolchain/clang-prebuilt/clang-r510928/bin/clang"

"$HERE/build-skyward.sh"
"$HERE/build-busybox.sh"
"$HERE/build-recovery-kernel.sh"

# Bring-up helper: display RDMA0 programming and touch power/reset.
mkdir -p "$REC/out"
"$CLANG" --target=aarch64-linux-gnu -Os -ffreestanding -fno-stack-protector \
  -fno-builtin -nostdlib -static -Wl,-e,_start \
  -o "$REC/out/nikel-bringup" "$REC/init/nikel-bringup.c"

"$HERE/make-recovery-ramdisk.sh"

PACKER="$REC/skyward/target/release/skyward-pack"
SKY="$REC/skyward/target-static23/aarch64-linux-android/release/skyward"
SYSINIT="$REC/skyward/target-static23/aarch64-linux-android/release/system-init"
COMMON=(
  --stock "$ROOT/backup/recovery-current-p1.img"
  --ramdisk "$REC/out/ramdisk-nikel.cpio.gz"
  --binary "$SKY" --system-init "$SYSINIT"
  --config "$REC/skyward/devices/nikel.toml"
  --font "$REC/assets/MiSansVF-cjk-ascii.ttf"
  --mono "$REC/skyward/resources/fonts/KirkMono-Regular.ttf"
  --mono-license "$REC/skyward/resources/fonts/KirkMono-OFL.txt"
)

"$PACKER" legacy "${COMMON[@]}" \
  --kernel "$REC/build/kernel/arch/arm64/boot/Image.gz" \
  --dtb "$REC/assets/nikel-recovery.dtb" \
  --out "$REC/out/skyward-nikel-6.6.img"
"$PACKER" legacy "${COMMON[@]}" --out "$REC/out/skyward-nikel-3.18-test.img"

( cd "$REC/out" && sha256sum skyward-nikel-6.6.img skyward-nikel-3.18-test.img \
  ramdisk-nikel.cpio.gz ../build/kernel/arch/arm64/boot/Image.gz > SHA256SUMS )
cat "$REC/out/SHA256SUMS"
