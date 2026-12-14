#!/bin/sh
# Exercise the nikel sensors HAL on a running device.
#
# Read-only with respect to Android services: it queries sensorservice and runs
# the standalone smoke client.  It never reboots or restarts anything.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
BUNDLE=${1:-"$ROOT/build-gpu/sensors/bundle"}
ADB=${ADB:-adb}
SMOKE="$BUNDLE/test/sensors_hal_smoke"

"$ADB" wait-for-device

echo "== service check android.hardware.sensors.ISensors/default"
"$ADB" shell 'service check android.hardware.sensors.ISensors/default' || true

echo
echo "== sensor list (dumpsys sensorservice)"
"$ADB" shell 'dumpsys sensorservice' 2>&1 | sed -n '/Sensor List:/,/Fusion States:/p' | head -40 || true

echo
echo "== dumpsys sensorservice (head)"
"$ADB" shell 'dumpsys sensorservice' 2>&1 | head -40 || true

echo
echo "== standalone smoke client (direct ISensors + FMQ, 8 s)"
if [ -f "$SMOKE" ]; then
    "$ADB" push "$SMOKE" /data/local/tmp/sensors_hal_smoke >/dev/null
    "$ADB" shell chmod 0755 /data/local/tmp/sensors_hal_smoke
    if [ -f "$BUNDLE/test/sensors_hal_smoke-runtime" ]; then
        "$ADB" push "$BUNDLE/test/sensors_hal_smoke-runtime" \
            /data/local/tmp/sensors_hal_smoke-runtime >/dev/null
        "$ADB" shell chmod 0755 /data/local/tmp/sensors_hal_smoke-runtime
    fi
    "$ADB" shell '/data/local/tmp/sensors_hal_smoke 8' 2>&1 | head -120 || {
        echo "vintf smoke client failed; trying the runtime client"
        "$ADB" shell '/data/local/tmp/sensors_hal_smoke-runtime 8' 2>&1 | head -120 || true
    }
else
    echo "smoke client not found at $SMOKE"
fi

echo
echo "== orientation probe (rotate the phone now; 20 s)"
"$SCRIPT_DIR/test-orientation.sh" 20 || true

echo
echo "== HAL log"
"$ADB" shell 'cat /data/local/tmp/sensors-hal.log 2>/dev/null || true' | tail -60

echo
echo "== logcat (NikelSensors / sensors-hal / sensorservice errors)"
"$ADB" logcat -d -s NikelSensors:S sensors-hal-nikel:S SensorService:S 2>/dev/null | tail -80 || true

echo
echo "test-sensors: done"
