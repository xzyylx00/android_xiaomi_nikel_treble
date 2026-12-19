#!/bin/bash
# Build Skyward (host packer + Android recovery binary) under recovery/.
set -euo pipefail
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REC=$(CDPATH= cd -- "$HERE/.." && pwd)
export RUSTUP_HOME="$REC/.toolchain/rustup"
export CARGO_HOME="$REC/.toolchain/cargo"
export PATH="$CARGO_HOME/bin:$PATH"
export ANDROID_NDK_HOME="${ANDROID_NDK_HOME:-$REC/../build-gpu/android-ndk-r27c}"
cd "$REC/skyward"
cargo build --release -p skyward-pack
# Static API 23 avoids depending on the Android 15 bionic shared libraries
# in the slim Android 6 recovery ramdisk, and matches its property area.
RUSTFLAGS="-C target-feature=+crt-static" cargo ndk -t arm64-v8a --platform 23 \
  build --release -p skyward -p skyward-system-init --target-dir target-static23
