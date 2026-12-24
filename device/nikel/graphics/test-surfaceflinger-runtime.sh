#!/bin/bash
# Runtime SurfaceFlinger validation for the nikel Panfrost + Mesa vendor EGL
# and the composer3/allocator HAL bundles.
#
# DEFAULT IS CHECK-ONLY: it only prints what is staged and what is missing.
# Nothing on the device is changed and SurfaceFlinger is not restarted.
#
#   ./test-surfaceflinger-runtime.sh --check
#   ./test-surfaceflinger-runtime.sh --run [--keep-egl]
#
# --run deploys the bundles found under build-gpu/, starts the composer and
# allocator services, restarts SurfaceFlinger, and captures logcat, dumpsys,
# screencap and the fb0 contents.  Only use it after both HAL bundles exist.
set -u

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
ADB=${ADB:-adb}
MODE=check
KEEP_EGL=0

for arg in "$@"; do
	case "$arg" in
	--check) MODE=check ;;
	--run) MODE=run ;;
	--keep-egl) KEEP_EGL=1 ;;
	-h|--help)
		sed -n '2,15p' "$0"
		exit 0
		;;
	*)
		echo "unknown argument: $arg" >&2
		exit 2
		;;
	esac
done

COMPOSER_BUNDLE=""
for c in "$ROOT"/build-gpu/composer3/bundle/vendor \
	 "$ROOT"/build-gpu/composer3/bundle \
	 "$ROOT"/build-gpu/composer3/vendor; do
	[ -d "$c" ] && { COMPOSER_BUNDLE="$c"; break; }
done
COMPOSER_BIN="$ROOT/build-gpu/composer3/cmake/android.hardware.graphics.composer3-service.nikel"
COMPOSER_RC="$ROOT/device/nikel/graphics/composer/rc/android.hardware.graphics.composer3-service.nikel.rc"
COMPOSER_VINTF="$ROOT/device/nikel/graphics/composer/vintf/android.hardware.graphics.composer3-service.nikel.xml"

GRALLOC_BUNDLE=""
for g in "$ROOT"/build-gpu/gralloc*/bundle/vendor \
	 "$ROOT"/build-gpu/gralloc*/vendor \
	 "$ROOT"/device/nikel/graphics/gralloc/out/vendor \
	 "$ROOT"/device/nikel/graphics/gralloc/bundle/vendor; do
	[ -d "$g" ] && { GRALLOC_BUNDLE="$g"; break; }
done
GRALLOC_OUT="$ROOT/device/nikel/graphics/gralloc/out"

check_paths() {
	echo "composer bundle: ${COMPOSER_BUNDLE:-<missing>}"
	echo "composer cmake binary: $([ -f "$COMPOSER_BIN" ] && echo yes || echo no)"
	echo "composer rc/vintf: $([ -f "$COMPOSER_RC" ] && [ -f "$COMPOSER_VINTF" ] && echo yes || echo no)"
	echo "gralloc bundle: ${GRALLOC_BUNDLE:-<missing>}"
	echo "gralloc out binary: $([ -f "$GRALLOC_OUT/android.hardware.graphics.allocator-service.nikel" ] && echo yes || echo no)"
	if [ -z "$COMPOSER_BUNDLE" ] && [ ! -f "$COMPOSER_BIN" ]; then
		echo "WARNING: no composer binary staged"
	fi
	if [ -z "$GRALLOC_BUNDLE" ] && [ ! -f "$GRALLOC_OUT/android.hardware.graphics.allocator-service.nikel" ]; then
		echo "WARNING: no gralloc/allocator bundle staged"
	fi
}

if [ "$MODE" = check ]; then
	check_paths
	echo
	echo "check-only: device untouched, SurfaceFlinger not restarted."
	echo "run with --run only after both HAL bundles exist."
	exit 0
fi

check_paths
if [ -z "$COMPOSER_BUNDLE" ] && [ ! -f "$COMPOSER_BIN" ]; then
	echo "refusing --run: no composer binary" >&2
	exit 1
fi
if [ -z "$GRALLOC_BUNDLE" ] && [ ! -f "$GRALLOC_OUT/android.hardware.graphics.allocator-service.nikel" ]; then
	echo "refusing --run: no gralloc/allocator bundle" >&2
	exit 1
fi

$ADB root >/dev/null 2>&1 || true
$ADB wait-for-device
for i in $(seq 1 15); do
	st=$($ADB get-state 2>/dev/null || true)
	[ "$st" = device ] && break
	sleep 2
done
[ "$st" = device ] || { echo "adb device not ready" >&2; exit 1; }

STAMP=$(date +%Y%m%d-%H%M%S)
OUT="${SF_RUNTIME_OUT:-/tmp/sf-runtime-$STAMP}"
mkdir -p "$OUT"

echo "deploying composer..."
if [ -n "$COMPOSER_BUNDLE" ]; then
	$ADB push "$COMPOSER_BUNDLE/." /vendor/
else
	$ADB shell 'mkdir -p /vendor/bin/hw /vendor/etc/init /vendor/etc/vintf/manifest'
	$ADB push "$COMPOSER_BIN" /vendor/bin/hw/android.hardware.graphics.composer3-service.nikel
	$ADB push "$COMPOSER_RC" /vendor/etc/init/
	$ADB push "$COMPOSER_VINTF" /vendor/etc/vintf/manifest/
fi
echo "deploying gralloc/allocator..."
if [ -n "$GRALLOC_BUNDLE" ]; then
	$ADB push "$GRALLOC_BUNDLE/." /vendor/
else
	$ADB shell 'mkdir -p /vendor/bin/hw /vendor/lib64 /vendor/etc/init /vendor/etc/vintf/manifest'
	$ADB push "$GRALLOC_OUT/android.hardware.graphics.allocator-service.nikel" /vendor/bin/hw/
	[ -f "$GRALLOC_OUT/libmapper.nikel.so" ] && \
		$ADB push "$GRALLOC_OUT/libmapper.nikel.so" /vendor/lib64/
	for rc in $(find "$ROOT/device/nikel/graphics/gralloc" -name '*.rc' 2>/dev/null); do
		$ADB push "$rc" /vendor/etc/init/
	done
	for xml in $(find "$ROOT/device/nikel/graphics/gralloc" -path '*vintf*' -name '*.xml' 2>/dev/null); do
		$ADB push "$xml" /vendor/etc/vintf/manifest/
	done
fi

$ADB shell 'chmod 0755 /vendor/bin/hw/*composer* /vendor/bin/hw/*allocator* /vendor/bin/hw/*gralloc* 2>/dev/null || true'

# The cust bind mount normally provides the EGL driver; use the persist
# property only if the boot build did not set ro.hardware.egl.
EGL=$($ADB shell 'getprop ro.hardware.egl' | tr -d '\r')
if [ "$EGL" != mt6797 ]; then
	$ADB shell 'setprop persist.graphics.egl mt6797'
	echo "set persist.graphics.egl=mt6797"
fi

# Composer service name is fixed by the vendor rc.
$ADB shell 'setprop ctl.restart vendor.hwcomposer-3-nikel 2>/dev/null ||
	    setprop ctl.start vendor.hwcomposer-3-nikel' || true

# Allocator service name comes from whatever rc the gralloc bundle shipped.
ALLOC_SVC=$($ADB shell 'grep -h "^service " /vendor/etc/init/*.rc 2>/dev/null |
	awk "/allocator|gralloc/ {print \$2; exit}"' | tr -d '\r')
if [ -n "$ALLOC_SVC" ]; then
	echo "starting allocator service $ALLOC_SVC"
	$ADB shell "setprop ctl.restart $ALLOC_SVC 2>/dev/null ||
		    setprop ctl.start $ALLOC_SVC" || true
else
	for cand in android.hardware.graphics.allocator-service.nikel \
		    android.hardware.graphics.allocator-service \
		    vendor.gralloc-allocator; do
		$ADB shell "setprop ctl.restart $cand 2>/dev/null ||
			    setprop ctl.start $cand" >/dev/null 2>&1 || true
		sleep 1
		if $ADB shell 'service list' 2>/dev/null | grep -q 'android.hardware.graphics.allocator'; then
			ALLOC_SVC=$cand
			break
		fi
	done
	[ -n "$ALLOC_SVC" ] || echo "WARNING: no allocator/gralloc service found in /vendor/etc/init" >&2
fi

sleep 3
$ADB shell 'service list' > "$OUT/service-list-before-sf.txt" 2>&1 || true
$ADB shell 'logcat -c' >/dev/null 2>&1 || true
$ADB shell 'setprop ctl.restart surfaceflinger 2>/dev/null ||
	    (setprop ctl.stop surfaceflinger; setprop ctl.start surfaceflinger)' || true
sleep 8

$ADB shell 'logcat -d -b all -v threadtime' > "$OUT/logcat.txt" 2>&1 || true
$ADB shell 'dumpsys SurfaceFlinger' > "$OUT/dumpsys-surfaceflinger.txt" 2>&1 || true
$ADB shell 'service list' > "$OUT/service-list.txt" 2>&1 || true
$ADB shell 'getprop | grep -iE "egl|gpu|gralloc|composer"' > "$OUT/props.txt" 2>&1 || true
$ADB shell 'screencap -p /data/local/tmp/sf-runtime.png' >/dev/null 2>&1 || true
$ADB pull /data/local/tmp/sf-runtime.png "$OUT/sf-runtime.png" >/dev/null 2>&1 || true
$ADB exec-out 'dd if=/dev/fb0 bs=1048576 count=8 2>/dev/null' > "$OUT/fb0.raw" 2>/dev/null || true

if [ -s "$OUT/fb0.raw" ] && command -v python3 >/dev/null 2>&1; then
	python3 - "$OUT/fb0.raw" "$OUT/fb0.png" <<'PY' || true
import struct, sys, zlib
src, dst = sys.argv[1], sys.argv[2]
w, h = 1080, 1920
raw = open(src, 'rb').read(w*h*4)
if len(raw) != w*h*4:
    raise SystemExit(0)
rows = []
for y in range(h):
    row = raw[y*w*4:(y+1)*w*4]
    out = bytearray(w*3)
    for x in range(w):
        b, g, r, a = row[x*4:x*4+4]
        out[x*3:x*3+3] = bytes((r, g, b))
    rows.append(b'\x00' + bytes(out))
def chunk(t, d):
    return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t+d) & 0xffffffff)
png = b'\x89PNG\r\n\x1a\n'
png += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
png += chunk(b'IDAT', zlib.compress(b''.join(rows), 9))
png += chunk(b'IEND', b'')
open(dst, 'wb').write(png)
PY
fi

grep -aiE 'surfaceflinger|renderengine|hwcomposer|composer|gralloc|EGL|Mali-T880' \
	"$OUT/logcat.txt" > "$OUT/graphics-lines.txt" 2>/dev/null || true
cp "$OUT/fb0.raw" "$OUT/fb0.raw.keep" 2>/dev/null || true

if [ "$KEEP_EGL" -eq 0 ]; then
	$ADB shell 'setprop persist.graphics.egl ""' >/dev/null 2>&1 || true
fi

echo "captured $OUT"
echo "  logcat.txt, dumpsys-surfaceflinger.txt, service-list.txt, props.txt"
echo "  sf-runtime.png, fb0.raw, fb0.png, graphics-lines.txt"
