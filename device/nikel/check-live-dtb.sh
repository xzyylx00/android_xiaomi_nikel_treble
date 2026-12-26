#!/bin/sh
# DTB regression guard for the nikel,vcodec live-DT bug.
#
# WHY THIS EXISTS
# ---------------
# Video playback broke: the vendor MediaTek OMX decoder
# (OMX.MTK.VIDEO.DECODER.AVC) needs /dev/Vcodec, which is created by
# nikel_vcodec.ko.  That module only probes if the LIVE device tree contains
# a node with compatible "nikel,vcodec".  The live DT is the one baked into
# p21: kexec_file_load() reuses the live DT and IGNORES
# /cust/kexec/camera.dtb.  The plain connectivity DTS has no such node; it
# exists only through device/nikel/nikel-codec.dtsi, which is included by
# device/nikel/dts/nikel-live.dts.
#
# So the deployed chain is:
#   device/nikel/dts/nikel-live.dts (+ nikel-codec.dtsi)
#     -> device/nikel/dtb/nikel-live.dtb
#       -> packed into the p21 boot image (appended after Image.gz)
#         -> p21 boots, live DT has /soc/vcodec
#           -> nikel_vcodec.ko probes, creates /dev/Vcodec
#             -> OMX.MTK.VIDEO.DECODER.AVC opens it, video plays
#
# Any break in that chain silently loses hardware decoding.  This guard
# re-derives the DTB and verifies the node is present.
#
# IMPORTANT: port/camera/kexec/dtb/camera-live-connectivity-v3-pd.dtb is the
# BASE that nikel-live.dts derives from -- it is EXPECTED to lack the node.
# It is not the deployed DT.  The guard reports that explicitly so nobody
# mistakes the baseline artifact for the live DT.
#
# Usage:
#   device/nikel/check-live-dtb.sh                 # default checks
#   device/nikel/check-live-dtb.sh --no-build      # skip the DTB rebuild
#   device/nikel/check-live-dtb.sh --dtb FILE ...  # also REQUIRE FILE to have
#                                                  # the node (fails if absent)
#   device/nikel/check-live-dtb.sh --self-test     # prove the guard detects
#                                                  # the bug, then exit
#
# Exit status: 0 if every required check passes, 1 otherwise.
# Host-side only.  Needs cpp, dtc, fdtget, fdtput on PATH; no device access.
set -u

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../.." && pwd)

BUILD_SCRIPT="$HERE/build-live-dtb.sh"
LIVE_DTB="$HERE/dtb/nikel-live.dtb"
# Baseline the nikel-live DTS is derived from: expected to LACK the node.
V3PD_DTB="$ROOT/port/camera/kexec/dtb/camera-live-connectivity-v3-pd.dtb"
# A DTB known to lack the node; used only by --self-test to prove the check
# is not a no-op.
KNOWN_BAD="$ROOT/port/camera/kexec/dtb/camera-live-connectivity-v3.dtb"
P21_DIR="$ROOT/backup/p21-images"

DO_BUILD=1
SELF_TEST=0
EXTRA_DTBS=""

while [ $# -gt 0 ]; do
	case "$1" in
		--no-build) DO_BUILD=0 ;;
		--self-test) SELF_TEST=1 ;;
		--dtb)
			[ $# -ge 2 ] || { echo "--dtb needs a path" >&2; exit 2; }
			EXTRA_DTBS="$EXTRA_DTBS $2"
			shift
			;;
		-h|--help) sed -n '2,45p' "$0"; exit 0 ;;
		*) EXTRA_DTBS="$EXTRA_DTBS $1" ;;
	esac
	shift
done

fails=0
checks=0
pass() { printf 'PASS  %s\n' "$*"; checks=$((checks + 1)); }
fail() { printf 'FAIL  %s\n' "$*"; checks=$((checks + 1)); fails=$((fails + 1)); }
info() { printf 'INFO  %s\n' "$*"; }

# has_vcodec FILE -> 0 present, 1 absent, 2 unreadable/missing
has_vcodec() {
	[ -f "$1" ] || return 2
	_comp=$(fdtget -t s "$1" /soc/vcodec compatible 2>/dev/null) || return 1
	printf '%s\n' "$_comp" | grep -qx 'nikel,vcodec'
}

# required_check FILE LABEL
required_check() {
	if [ ! -f "$1" ]; then
		fail "$2: missing file $1"
		return
	fi
	if has_vcodec "$1"; then
		pass "$2: /soc/vcodec compatible=\"nikel,vcodec\""
	else
		fail "$2: NO /soc/vcodec node with compatible \"nikel,vcodec\" ($1)"
	fi
}

# --- self-test mode: only prove absent/present discrimination ----------
if [ "$SELF_TEST" = 1 ]; then
	echo "== nikel live-DT vcodec guard -- self-test =="
	rc=0
	if [ ! -f "$KNOWN_BAD" ]; then
		echo "FAIL  self-test: missing known-bad DTB $KNOWN_BAD" >&2
		rc=1
	else
		if has_vcodec "$KNOWN_BAD"; then
			echo "FAIL  self-test: known-bad DTB unexpectedly HAS the node; guard is not discriminating"
			rc=1
		else
			echo "PASS  self-test: known-bad DTB correctly reported ABSENT -> guard detects the bug"
		fi
	fi
	if [ -f "$LIVE_DTB" ]; then
		if has_vcodec "$LIVE_DTB"; then
			echo "PASS  self-test: good DTB correctly reported PRESENT"
		else
			echo "FAIL  self-test: good DTB unexpectedly reported ABSENT"
			rc=1
		fi
	else
		echo "INFO  self-test: $LIVE_DTB absent (run without --no-build first)" >&2
	fi
	echo
	if [ "$rc" -eq 0 ]; then
		echo "RESULT: PASS (guard self-test)"
	else
		echo "RESULT: FAIL (guard self-test)"
	fi
	exit "$rc"
fi

echo "== nikel live-DT vcodec guard =="
echo "root: $ROOT"
echo

# --- 1. Rebuild the nikel-live DTB from source -------------------------
if [ "$DO_BUILD" = 1 ]; then
	if [ ! -f "$BUILD_SCRIPT" ]; then
		fail "build: missing $BUILD_SCRIPT"
	else
		echo "-- rebuilding nikel-live DTB (dtc warnings suppressed) --"
		_buildlog="$ROOT/.tmp/check-live-dtb-build.log"
		mkdir -p "$ROOT/.tmp" 2>/dev/null || _buildlog="/dev/null"
		if sh "$BUILD_SCRIPT" >"$_buildlog" 2>&1; then
			pass "build: device/nikel/build-live-dtb.sh succeeded"
			sed -n 's/^live codec DTB: /INFO  rebuilt /p' "$_buildlog"
		else
			fail "build: device/nikel/build-live-dtb.sh failed (see $_buildlog)"
			tail -5 "$_buildlog" 2>/dev/null
		fi
	fi
else
	info "build: skipped (--no-build)"
fi

# --- 2. The rebuilt DTB must carry the node ----------------------------
# This is the DT p21 must boot.
required_check "$LIVE_DTB" "nikel-live.dtb (p21 live DT source)"

# --- 3. Baseline v3-pd DTB is EXPECTED to lack the node ----------------
if [ -f "$V3PD_DTB" ]; then
	if has_vcodec "$V3PD_DTB"; then
		info "v3-pd baseline HAS nikel,vcodec (base changed) -- review whether nikel-codec.dtsi is now redundant"
	else
		pass "v3-pd baseline lacks nikel,vcodec as expected (it is the BASE, not the live DT)"
	fi
else
	info "v3-pd baseline not present, skipped: $V3PD_DTB"
fi

# --- 4. Extra DTBs the caller requires --------------------------------
for d in $EXTRA_DTBS; do
	required_check "$d" "required DTB $d"
done

# --- 5. The p21 deploy artifacts --------------------------------------
# The live DT is baked into the p21 boot image; that is what actually runs.
# Only boot-p21-*.img are p21 live-DT images.  The legacy boot-ramlog*.img
# first-stage images are NOT the live DT and are reported only.
if [ -d "$P21_DIR" ]; then
	for img in "$P21_DIR"/boot-p21-*.img; do
		[ -f "$img" ] || continue
		tmpd=$(mktemp -d 2>/dev/null) || continue
		if python3 - "$img" "$tmpd/dtb" <<'PY'
import struct, sys
src, out = sys.argv[1], sys.argv[2]
d = open(src, 'rb').read()
i = d.find(b'\xd0\x0d\xfe\xed')
if i < 0:
    sys.exit(1)
sz = struct.unpack('>I', d[i + 4:i + 8])[0]
if sz < 16 or i + sz > len(d):
    sys.exit(1)
open(out, 'wb').write(d[i:i + sz])
PY
		then
			required_check "$tmpd/dtb" "p21 image $(basename "$img") embedded DT"
		else
			info "p21 image $(basename "$img"): no appended DTB found, skipped"
		fi
		rm -rf "$tmpd"
	done
else
	info "p21 images not present, skipped: $P21_DIR"
fi

echo
if [ "$fails" -eq 0 ]; then
	echo "RESULT: PASS ($checks checks)"
	exit 0
else
	echo "RESULT: FAIL ($fails of $checks checks failed)"
	exit 1
fi
