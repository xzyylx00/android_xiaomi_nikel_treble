#!/bin/sh
# Deploy the nikel consumer IR HAL to a booted device and run the smoke test.
#
# HOST-SIDE SCRIPT.  It only touches /vendor (adds new files), /data/local/tmp
# and the manually started HAL process.  It never reboots, never restarts
# system_server/zygote/servicemanager and never calls "stop"/"start".
#
# Usage:
#   ./deploy-ir-device.sh [--runtime|--vintf] [--no-test] [--long]
#
#   --runtime   (default) stage the production vendor files, then run the
#               system-stability -runtime binary so the service can be
#               registered on an already-booted device.
#   --vintf     stage only the production vendor files; they take effect on
#               the next boot (servicemanager caches VINTF at start).
#   --no-test   do not run the on-device smoke test.
#   --long      include the 400 ms mark+space timing test.
#
# The kernel module must already be loaded (insmod nikel_irtx.ko), otherwise
# the HAL cannot open /dev/irtx.
#
# Requires: adb root (uid 0) and a writable /vendor rootfs.
set -eu

ADB=${ADB:-adb}
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

# When this script is run from bundle/test, the vendor tree is ../vendor.
if [ -d "$SCRIPT_DIR/../vendor" ]; then
    BUNDLE=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
elif [ -n "${NIKEL_IR_BUNDLE:-}" ]; then
    BUNDLE=$NIKEL_IR_BUNDLE
else
    BUNDLE=$(CDPATH= cd -- "$SCRIPT_DIR/../../../../build-gpu/ir/bundle" && pwd)
fi

MODE=runtime
RUN_TEST=1
LONG_ARGS=

for arg in "$@"; do
    case "$arg" in
        --runtime) MODE=runtime ;;
        --vintf) MODE=vintf ;;
        --no-test) RUN_TEST=0 ;;
        --long) LONG_ARGS=--long ;;
        -h|--help)
            sed -n '2,24p' "$0"
            exit 0 ;;
        *)
            echo "unknown argument: $arg" >&2
            exit 2 ;;
    esac
done

die() {
    echo "deploy-ir: $*" >&2
    exit 1
}

[ -d "$BUNDLE/vendor" ] || die "missing vendor bundle at $BUNDLE/vendor"
[ -x "$BUNDLE/vendor/bin/hw/android.hardware.ir-service.nikel" ] || \
    die "missing production HAL binary in $BUNDLE/vendor"
[ -x "$BUNDLE/test/android.hardware.ir-service.nikel-runtime" ] || \
    die "missing runtime HAL binary in $BUNDLE/test"
[ -x "$BUNDLE/test/nikel-ir-test-runtime" ] || \
    die "missing runtime test client in $BUNDLE/test"

echo "== deploy-ir: waiting for device =="
"$ADB" wait-for-device

ADB_UID=$("$ADB" shell id -u 2>/dev/null | tr -d '\r')
[ "$ADB_UID" = "0" ] || die "adb shell is uid '$ADB_UID', not root; run 'adb root' first"

echo "== deploy-ir: staging production vendor files =="
"$ADB" shell 'mkdir -p /vendor/bin/hw /vendor/etc/init /vendor/etc/vintf/manifest /vendor/etc/permissions'
"$ADB" push "$BUNDLE/vendor/bin/hw/android.hardware.ir-service.nikel" \
    /vendor/bin/hw/android.hardware.ir-service.nikel
"$ADB" push "$BUNDLE/vendor/etc/init/android.hardware.ir-service.nikel.rc" \
    /vendor/etc/init/android.hardware.ir-service.nikel.rc
"$ADB" push "$BUNDLE/vendor/etc/vintf/manifest/android.hardware.ir-service.nikel.xml" \
    /vendor/etc/vintf/manifest/android.hardware.ir-service.nikel.xml
"$ADB" push "$BUNDLE/vendor/etc/permissions/android.hardware.consumerir.xml" \
    /vendor/etc/permissions/android.hardware.consumerir.xml
"$ADB" shell 'chmod 0755 /vendor/bin/hw/android.hardware.ir-service.nikel; chmod 0644 /vendor/etc/init/android.hardware.ir-service.nikel.rc /vendor/etc/vintf/manifest/android.hardware.ir-service.nikel.xml /vendor/etc/permissions/android.hardware.consumerir.xml'

echo "== deploy-ir: checking /dev/irtx =="
if ! "$ADB" shell 'test -c /dev/irtx'; then
    die "/dev/irtx is missing; insmod nikel_irtx.ko first"
fi
"$ADB" shell 'chmod 0666 /dev/irtx'
"$ADB" shell 'ls -l /dev/irtx'

if [ "$MODE" = vintf ]; then
    echo
    echo "== deploy-ir: production files staged; VINTF takes effect at next boot =="
    echo "The running servicemanager cached the device manifest at boot, so the"
    echo "vintf-stable service cannot be registered until the device boots the"
    echo "image containing this fragment.  No reboot was performed by this script."
    exit 0
fi

echo
echo "== deploy-ir: pushing runtime (system-stability) smoke-test HAL =="
"$ADB" shell 'mkdir -p /data/local/tmp/ir'
"$ADB" push "$BUNDLE/test/android.hardware.ir-service.nikel-runtime" \
    /vendor/bin/hw/android.hardware.ir-service.nikel-runtime
"$ADB" push "$BUNDLE/test/nikel-ir-test-runtime" \
    /data/local/tmp/ir/nikel-ir-test-runtime
"$ADB" push "$BUNDLE/test/test-ir-device.sh" \
    /data/local/tmp/ir/test-ir-device.sh
"$ADB" push "$BUNDLE/test/deploy-ir-device.sh" \
    /data/local/tmp/ir/deploy-ir-device.sh
"$ADB" shell 'chmod 0755 /vendor/bin/hw/android.hardware.ir-service.nikel-runtime /data/local/tmp/ir/nikel-ir-test-runtime /data/local/tmp/ir/test-ir-device.sh'

echo "== deploy-ir: stopping any previous smoke-test instance =="
"$ADB" shell "pkill -f '^/vendor/bin/hw/android.hardware.ir-service.nikel-runtime' 2>/dev/null || true"

echo "== deploy-ir: starting runtime HAL =="
# adb shell keeps the pty open while the nohup'ed service owns it, so the
# client never returns on its own.  Bound it and ignore the timeout; the
# service is already running in the background at that point.
timeout 5 "$ADB" shell "cd /data/local/tmp/ir && nohup /vendor/bin/hw/android.hardware.ir-service.nikel-runtime </dev/null >hal.log 2>&1 &" || true
sleep 1

echo "== deploy-ir: service check =="
CHECK=$("$ADB" shell 'service check android.hardware.ir.IConsumerIr/default' | tr -d '\r')
echo "$CHECK"
case "$CHECK" in
    *found*) ;;
    *)
        echo "deploy-ir: service was not registered; hal.log follows" >&2
        "$ADB" shell 'cat /data/local/tmp/ir/hal.log' >&2 || true
        exit 1 ;;
esac

if [ "$RUN_TEST" = 1 ]; then
    echo
    echo "== deploy-ir: running on-device smoke test =="
    "$ADB" shell "sh /data/local/tmp/ir/test-ir-device.sh /data/local/tmp/ir/nikel-ir-test-runtime $LONG_ARGS" || \
        echo "deploy-ir: smoke test reported failures (see output above)" >&2
fi

echo
echo "== deploy-ir: HAL log =="
"$ADB" shell 'cat /data/local/tmp/ir/hal.log' || true
echo
echo "== deploy-ir: done =="
echo "Runtime HAL left running for inspection.  Stop it with:"
echo "  adb shell pkill -f android.hardware.ir-service.nikel-runtime"
echo "The production binary/rc/VINTF/permission files are staged in /vendor for the next boot."
