#!/bin/sh
# Read-only orientation probe: prints the framework's proposed rotation and the
# HAL accelerometer sample once a second while the user physically rotates the
# phone.  Nothing is changed on the device.
#
# Usage:
#   ./test-orientation.sh [seconds]
#
# Expected with the nikel board mount matrix (Android = raw_y, -raw_x, raw_z):
#   held upright in portrait          -> mProposedRotation=0
#   rotated to landscape (left edge)  -> mProposedRotation=1  (ROTATION_90)
#   upside-down portrait              -> mProposedRotation=2  (ROTATION_180)
#   rotated to landscape (right edge) -> mProposedRotation=3  (ROTATION_270)
#
# mProposedRotation is computed by WindowOrientationListener even when
# auto-rotate is locked.  To see the display actually follow, enable
# Settings > Display > Auto-rotate (or `settings put system
# accelerometer_rotation 1`).
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ADB=${ADB:-adb}
DURATION=${1:-30}

"$ADB" wait-for-device
echo "auto-rotate setting: $("$ADB" shell 'settings get system accelerometer_rotation' | tr -d '\r') (1 = on, 0 = locked)"
echo "user_rotation:       $("$ADB" shell 'settings get system user_rotation' | tr -d '\r')"
echo "time     proposed current accel(x,y,z)              raw(x,y,z)"
echo "-------- -------- ------- -------------------------- ----------------------"

i=0
while [ "$i" -lt "$DURATION" ]; do
    "$ADB" shell '
        p=$(dumpsys window displays 2>/dev/null | sed -n "s/.*mProposedRotation=\(.*\)$/\1/p" | head -1)
        c=$(dumpsys window displays 2>/dev/null | sed -n "s/.*mCurrentRotation=\(.*\)$/\1/p" | head -1)
        a=$(dumpsys sensorservice 2>/dev/null | sed -n "/BMI160 Accelerometer: last/,+1p" | tail -1 | sed "s/.*) //")
        r=$(printf "%s %s %s" \
            "$(cat /sys/bus/iio/devices/iio:device0/in_accel_x_raw 2>/dev/null)" \
            "$(cat /sys/bus/iio/devices/iio:device0/in_accel_y_raw 2>/dev/null)" \
            "$(cat /sys/bus/iio/devices/iio:device0/in_accel_z_raw 2>/dev/null)")
        printf "%s %-8s %-7s %-26s %s\n" "$(date +%H:%M:%S)" "$p" "$c" "$a" "$r"
    ' | tr -d '\r'
    i=$((i + 1))
    sleep 1
done
