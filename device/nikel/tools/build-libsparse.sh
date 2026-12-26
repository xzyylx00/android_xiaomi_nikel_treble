#!/bin/sh
# Build img2simg / simg2img from the AOSP libsparse sources in this tree.
#
# WHY: an earlier release hand-rolled a sparse encoder and emitted chunk types
# 0x0001/0x0003 instead of the spec values 0xCAC1 (raw) / 0xCAC2 (fill).
# `fastboot flash cust` then failed with
#     Invalid sparse file format at header magic
# Always generate sparse images with these tools, never by hand.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
L="$ROOT/AOSP/system/core/libsparse"
B="$ROOT/AOSP/system/libbase"
CXX=${CXX:-/home/user/toolchain/clang-prebuilt/clang-r510928/bin/clang++}

[ -d "$L" ] || { echo "missing $L" >&2; exit 1; }
[ -d "$B" ] || { echo "missing $B" >&2; exit 1; }

# _POSIX_C_SOURCE makes glibc expose the POSIX strerror_r that
# libbase/posix_strerror_r.cpp expects (it #undefs _GNU_SOURCE first).
COMMON="-O2 -std=c++20 -D_POSIX_C_SOURCE=200112L -I$L/include -I$L -I$B/include -Wno-everything"
SRCS="$L/sparse.cpp $L/sparse_read.cpp $L/sparse_crc32.cpp $L/output_file.cpp \
      $L/backed_block.cpp $L/sparse_err.cpp $B/mapped_file.cpp \
      $B/stringprintf.cpp $B/strings.cpp $B/posix_strerror_r.cpp"

for t in img2simg simg2img; do
    # shellcheck disable=SC2086
    $CXX $COMMON -o "$HERE/$t" "$L/$t.cpp" $SRCS -lz
    echo "built $HERE/$t"
done
