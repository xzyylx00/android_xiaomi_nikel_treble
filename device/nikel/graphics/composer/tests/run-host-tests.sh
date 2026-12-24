#!/bin/sh
# Host-side tests for composer buffer parsing / YUV conversion.
# Does not need the Android NDK or a device.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT=${OUT:-/tmp/nikel-composer-tests}
mkdir -p "$OUT"

CXX=${CXX:-g++}
CXXFLAGS=${CXXFLAGS:-"-std=c++17 -O2 -Wall -Wextra"}

"$CXX" $CXXFLAGS -I"$SCRIPT_DIR/.." \
    "$SCRIPT_DIR/yuv-converter-test.cpp" \
    "$SCRIPT_DIR/../src/YuvConverter.cpp" \
    -o "$OUT/yuv-converter-test"

"$OUT/yuv-converter-test"
