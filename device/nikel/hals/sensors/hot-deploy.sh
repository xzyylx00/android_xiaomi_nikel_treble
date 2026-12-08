#!/bin/sh
# Hot-deploy the nikel sensors HAL on an already booted device.
#
# This replaces only /vendor/bin/hw/android.hardware.sensors-service.nikel and
# restarts the init service.  The VINTF fragment and init rc are already on the
# device from the v10 boot, so no reboot is needed and nothing else is touched.
#
# Usage:
#   ./hot-deploy.sh              # back up the current binary, install the new one
#   ./hot-deploy.sh --status     # show installed/backup hashes and service state
#   ./hot-deploy.sh --rollback   # reinstall the most recent host-side backup
#
# The first run saves the current /vendor binary under
# build-gpu/sensors/rollback/android.hardware.sensors-service.nikel.<hash8>.
# That file is the exact rollback payload.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
BUNDLE=${BUNDLE:-"$ROOT/build-gpu/sensors/bundle"}
ADB=${ADB:-adb}
SERVICE=sensors-hal-nikel
SERVICE_NAME=android.hardware.sensors.ISensors/default
TARGET=/vendor/bin/hw/android.hardware.sensors-service.nikel
BACKUP_DIR=${NIKEL_SENSORS_ROLLBACK:-"$(dirname "$BUNDLE")/rollback"}
MODE=deploy
case "${1:-}" in
    --status) MODE=status ;;
    --rollback) MODE=rollback ;;
    --deploy|"") ;;
    *) echo "usage: $0 [--status|--rollback]" >&2; exit 2 ;;
esac

"$ADB" wait-for-device
if [ "$("$ADB" shell id -u 2>/dev/null | tr -d '\r')" != "0" ]; then
    "$ADB" root >/dev/null 2>&1 || true
    "$ADB" wait-for-device
fi

if ! "$ADB" shell 'test -w /vendor/bin' >/dev/null 2>&1; then
    echo "hot-deploy: /vendor is not writable; refusing to touch anything" >&2
    exit 2
fi

remote_hash() {
    "$ADB" shell "sha256sum $TARGET 2>/dev/null | cut -d' ' -f1" | tr -d '\r'
}

show_status() {
    echo "device $SERVICE: $("$ADB" shell "getprop init.svc.$SERVICE" | tr -d '\r')"
    echo "device pid:        $("$ADB" shell "pidof android.hardware.sensors-service.nikel" | tr -d '\r')"
    echo "installed sha256:  $(remote_hash)"
    echo "service check:"
    "$ADB" shell "service check $SERVICE_NAME" || true
    if [ -d "$BACKUP_DIR" ]; then
        echo "host backups:"
        for f in "$BACKUP_DIR"/android.hardware.sensors-service.nikel.*; do
            [ -f "$f" ] || continue
            echo "  $(sha256sum "$f" | awk '{print $1}')  $f"
        done
    fi
}

if [ "$MODE" = status ]; then
    show_status
    exit 0
fi

if [ "$MODE" = rollback ]; then
    LAST=
    if [ -f "$BACKUP_DIR/rollback-target" ]; then
        LAST=$(cat "$BACKUP_DIR/rollback-target")
    fi
    if [ -z "$LAST" ] || [ ! -f "$LAST" ]; then
        LAST=$(ls -t "$BACKUP_DIR"/android.hardware.sensors-service.nikel.* 2>/dev/null | head -1 || true)
    fi
    if [ -z "$LAST" ] || [ ! -f "$LAST" ]; then
        echo "hot-deploy: no host-side backup in $BACKUP_DIR" >&2
        exit 1
    fi
    echo "hot-deploy: rolling back from $LAST"
    echo "hot-deploy: rollback sha256 $(sha256sum "$LAST" | awk '{print $1}')"
    "$ADB" push "$LAST" "$TARGET"
else
    NEW="$BUNDLE/vendor/bin/hw/android.hardware.sensors-service.nikel"
    [ -f "$NEW" ] || {
        echo "hot-deploy: missing $NEW (run build-sensors.sh first)" >&2
        exit 1
    }
    NEW_HASH=$(sha256sum "$NEW" | awk '{print $1}')
    mkdir -p "$BACKUP_DIR"
    CURRENT=$(remote_hash)
    SHORT=$(printf '%s' "$CURRENT" | cut -c1-8)
    if [ -n "$CURRENT" ] && [ "$CURRENT" != "$NEW_HASH" ]; then
        BACKUP="$BACKUP_DIR/android.hardware.sensors-service.nikel.$SHORT"
        if [ ! -f "$BACKUP" ]; then
            echo "hot-deploy: backing up current $CURRENT"
            "$ADB" pull "$TARGET" "$BACKUP" >/dev/null
        fi
        echo "$BACKUP" > "$BACKUP_DIR/rollback-target"
    fi
    echo "hot-deploy: installing $NEW_HASH"
    "$ADB" push "$NEW" "$TARGET"
fi

"$ADB" shell "chmod 0755 $TARGET; restorecon $TARGET 2>/dev/null || true"
"$ADB" shell "setprop ctl.restart $SERVICE"
# init restarts the process synchronously; give binder/servicemanager a moment.
sleep 3

echo
show_status
echo
echo "sensor list (first entries):"
"$ADB" shell 'dumpsys sensorservice 2>/dev/null | sed -n "/Sensor List:/,/Fusion States:/p" | head -20' || true
echo
echo "last accelerometer samples:"
"$ADB" shell 'dumpsys sensorservice 2>/dev/null | sed -n "/BMI160 Accelerometer: last/,+4p"' || true
echo
echo "HAL log (mount matrix / errors):"
"$ADB" shell 'logcat -d -v brief 2>/dev/null | grep -E "sensors: .*matrix|E android.hardware.sensors" | tail -20' || true
echo
echo "hot-deploy: done; no reboot was performed."
