#!/bin/bash
# Build the static aarch64 BusyBox (1.38.0) used by the nikel recovery
# ramdisk.  TWRP's BusyBox 1.22.1 is replaced by this current upstream
# build, compiled with the Zig cross compiler (no NDK dependency).
set -euo pipefail
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REC=$(CDPATH= cd -- "$HERE/.." && pwd)
ROOT=$(CDPATH= cd -- "$REC/.." && pwd)

VERSION=1.38.0
SHA256=34f9ea6ff8636f2c9241153b9114eefa9e65674a45318ae1ef95bb5f31c53bb2
CACHE="$REC/.toolchain/busybox"
TARBALL="$CACHE/busybox-$VERSION.tar.bz2"
ZIG=${ZIG:-$REC/.toolchain/zig-0.17.1/zig}
if [ ! -x "$ZIG" ] && [ -x "$ROOT/.tmp/zig/0.17.1/zig" ]; then
  ZIG="$ROOT/.tmp/zig/0.17.1/zig"
fi
if [ ! -x "$ZIG" ] && [ -f "$ROOT/download/zig-x86_64-linux-0.17.1.tar.gz" ] && command -v tar >/dev/null; then
  mkdir -p "$REC/.toolchain"
  mkdir -p "$REC/.toolchain/zig-0.17.1"
  tar -xzf "$ROOT/download/zig-x86_64-linux-0.17.1.tar.gz" -C "$REC/.toolchain/zig-0.17.1" --strip-components=1
  ZIG="$REC/.toolchain/zig-0.17.1/zig"
fi
if [ ! -x "$ZIG" ]; then
  echo "error: zig compiler not found; put it at $REC/.toolchain/zig-0.17.1/zig" >&2
  exit 1
fi
STRIP=${STRIP:-$HOME/toolchain/clang-prebuilt/clang-r510928/bin/llvm-strip}
if [ ! -x "$STRIP" ]; then
  STRIP=$(command -v llvm-strip || command -v llvm-strip-18 || true)
fi
if [ -z "$STRIP" ] || [ ! -x "$STRIP" ]; then
  echo "error: llvm-strip not found; set STRIP=/path/to/llvm-strip" >&2
  exit 1
fi
WORK="$REC/work/busybox-$VERSION"
OUT="$REC/out/busybox-$VERSION"

if [ ! -f "$TARBALL" ]; then
  mkdir -p "$CACHE"
  echo "fetching busybox-$VERSION from busybox.net ..."
  curl -fsSL --retry 3 -o "$TARBALL.part" "https://busybox.net/downloads/busybox-$VERSION.tar.bz2"
  mv "$TARBALL.part" "$TARBALL"
fi
actual=$(sha256sum "$TARBALL" | cut -d' ' -f1)
if [ "$actual" != "$SHA256" ]; then
  echo "error: $TARBALL has sha256 $actual, expected $SHA256" >&2
  exit 1
fi

rm -rf "$WORK"
mkdir -p "$WORK"
tar -xjf "$TARBALL" -C "$WORK" --strip-components=1
cp "$REC/configs/busybox-$VERSION.config" "$WORK/.config"

mkdir -p "$WORK/.hosttools"
cat > "$WORK/.hosttools/cc" <<WRAP
#!/bin/sh
exec "$ZIG" cc -target aarch64-linux-musl "\$@"
WRAP
cat > "$WORK/.hosttools/ar" <<WRAP
#!/bin/sh
exec "$ZIG" ar "\$@"
WRAP
chmod +x "$WORK/.hosttools/cc" "$WORK/.hosttools/ar"

(
  cd "$WORK"
  make -j"$(nproc)" ARCH=arm64 CROSS_COMPILE= CC="$WORK/.hosttools/cc" AR="$WORK/.hosttools/ar" STRIP="$STRIP" busybox
  rm -rf "$WORK/install"
  make ARCH=arm64 CROSS_COMPILE= CC="$WORK/.hosttools/cc" AR="$WORK/.hosttools/ar" STRIP="$STRIP" install CONFIG_PREFIX="$WORK/install" >/dev/null
)

mkdir -p "$REC/out"
install -m 0755 "$WORK/busybox" "$OUT"
# The applet names the build installs, one per line; 'busybox', 'init' and
# 'linuxrc' are left out because the recovery keeps its own at /init and
# /sbin/busybox.
find "$WORK/install" -mindepth 2 -type l -printf '%f\n' | sort -u | grep -vxE 'busybox|init|linuxrc' > "$OUT.applets"
echo "busybox: $OUT ($(stat -c %s "$OUT") bytes, $(wc -l < "$OUT.applets") applets), sha256 $(sha256sum "$OUT" | cut -d' ' -f1)"
