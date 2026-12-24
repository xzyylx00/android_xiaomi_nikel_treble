#!/usr/bin/env python3
"""Patch arm64 Image header fields used by old MTK LK."""
import gzip
import struct
import sys
from pathlib import Path

if len(sys.argv) != 5:
    raise SystemExit("usage: patch_image_header.py <Image> <out.gz> <text_offset_hex> <flags_hex>")

src, dst, off, flags = sys.argv[1], sys.argv[2], int(sys.argv[3], 0), int(sys.argv[4], 0)
d = bytearray(Path(src).read_bytes())
struct.pack_into("<Q", d, 8, off)
struct.pack_into("<Q", d, 24, flags)
Path(dst).write_bytes(gzip.compress(bytes(d), 9))
print(f"{dst}: text_offset=0x{off:x} flags=0x{flags:x} gz={Path(dst).stat().st_size}")
