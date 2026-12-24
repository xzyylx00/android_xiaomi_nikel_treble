#!/bin/sh
# Deploy and test the nikel AIDL V3 vibrator HAL.
#
#   ./deploy-test.sh build
#   ./deploy-test.sh stage-gpu016        # host-side, updates the vendor ramdisk source
#   ./deploy-test.sh deploy-runtime      # adb: swap the running stub for a direct HAL test
#   ./deploy-test.sh test-hal            # adb: idlcli + sysfs checks (direct HAL)
#   ./deploy-test.sh test-framework      # adb: framework path (requires a boot after install)
#   ./deploy-test.sh save-logs
#
# IMPORTANT: replacing a HAL at runtime invalidates system_server's cached
# binder proxy.  The framework will NOT re-bind without a boot (and we must
# not restart system_server/zygote).  deploy-runtime is therefore only for
# direct idlcli tests; gpu016 must use the boot-time vendor ramdisk install.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../../.." && pwd)
BUILD=${NIKEL_VIBRATOR_BUILD:-"$ROOT/build-gpu/vibrator"}
BUNDLE="$BUILD/bundle"
ADB=${ADB:-adb}
SERIAL=${SERIAL:-}
LOG_DIR=${LOG_DIR:-/tmp/vibrator-runtime}

adb_cmd() {
    if [ -n "$SERIAL" ]; then
        "$ADB" -s "$SERIAL" "$@"
    else
        "$ADB" "$@"
    fi
}

require_device() {
    if ! adb_cmd get-state >/dev/null 2>&1; then
        echo "deploy-test: no adb device (set SERIAL=... if needed)" >&2
        exit 1
    fi
}

case "${1:-}" in
    build)
        "$SCRIPT_DIR/build-vibrator.sh"
        ;;
    stage-gpu016)
        echo "deploy-test: copying bundle into device/nikel/vendor-ramdisk"
        cp -f "$BUNDLE/vendor/bin/hw/android.hardware.vibrator-service.nikel" \
              "$ROOT/device/nikel/vendor-ramdisk/bin/hw/"
        cp -f "$BUNDLE/vendor/etc/init/android.hardware.vibrator-service.nikel.rc" \
              "$ROOT/device/nikel/vendor-ramdisk/etc/init/"
        cp -f "$BUNDLE/vendor/etc/vintf/manifest/android.hardware.vibrator-service.nikel.xml" \
              "$ROOT/device/nikel/vendor-ramdisk/etc/vintf/manifest/"
        rm -f "$ROOT/device/nikel/vendor-ramdisk/bin/hw/android.hardware.vibrator-service.example" \
              "$ROOT/device/nikel/vendor-ramdisk/lib64/android.hardware.vibrator-V2-ndk.so"
        echo "deploy-test: ramdisk source updated; repack for gpu016"
        ;;
    deploy-runtime)
        require_device
        echo "WARNING: this stops the running vibrator HAL. system_server will"
        echo "WARNING: keep a dead binder until the next boot; use only for"
        echo "WARNING: direct idlcli testing on the current boot."
        adb_cmd shell 'mount -o rw,remount /vendor 2>/dev/null || true'
        # Stop first: replacing the file of a running process fails with
        # ETXTBSY.  This is the only state-changing step in this script.
        adb_cmd shell 'stop vendor.vibrator-default || true'
        sleep 1
        adb_cmd push "$BUNDLE/vendor/bin/hw/android.hardware.vibrator-service.nikel" \
              /vendor/bin/hw/android.hardware.vibrator-service.nikel
        adb_cmd shell 'chmod 0755 /vendor/bin/hw/android.hardware.vibrator-service.nikel'
        adb_cmd push "$BUNDLE/vendor/etc/init/android.hardware.vibrator-service.nikel.rc" \
              /vendor/etc/init/android.hardware.vibrator-service.nikel.rc
        adb_cmd push "$BUNDLE/vendor/etc/vintf/manifest/android.hardware.vibrator-service.nikel.xml" \
              /vendor/etc/vintf/manifest/android.hardware.vibrator-service.nikel.xml
        # init only knows the old service stanza on this boot.  Install the
        # new binary over the stub path so "start vendor.vibrator-default"
        # launches our backend for the direct HAL test.
        adb_cmd shell 'cp -f /vendor/bin/hw/android.hardware.vibrator-service.nikel \
                       /vendor/bin/hw/android.hardware.vibrator-service.example'
        adb_cmd shell 'start vendor.vibrator-default'
        sleep 1
        adb_cmd shell 'service check android.hardware.vibrator.IVibrator/default;
                       service check android.hardware.vibrator.IVibratorManager/default'
        ;;
    test-hal)
        require_device
        echo "== service registration =="
        adb_cmd shell 'service check android.hardware.vibrator.IVibrator/default;
                       service check android.hardware.vibrator.IVibratorManager/default'
        echo "== capabilities (expect ON_CALLBACK|PERFORM_CALLBACK|COMPOSE_EFFECTS = 35) =="
        adb_cmd shell 'idlcli vibrator getCapabilities'
        adb_cmd shell 'idlcli vibrator getSupportedEffects'
        adb_cmd shell 'idlcli vibrator getSupportedPrimitives'
        echo "== 3 s on: sysfs must read 1 while running, 0 afterwards =="
        adb_cmd shell 'idlcli vibrator on 3000 >/dev/null 2>&1 & sleep 0.4; \
                       echo -n "enable during: "; cat /sys/class/timed_output/vibrator/enable; \
                       sleep 3.0; echo -n "enable after:  "; cat /sys/class/timed_output/vibrator/enable'
        adb_cmd shell 'idlcli vibrator off; echo -n "enable after off: "; \
                       cat /sys/class/timed_output/vibrator/enable'
        echo "== HAL logs =="
        adb_cmd shell 'dmesg | grep -i nikel-vibrator | tail -20 || true'
        adb_cmd shell 'logcat -d -s nikel-vibrator:* 2>/dev/null | tail -20 || true'
        echo "The phone should have buzzed for ~3 seconds during the sysfs check."
        ;;
    test-framework)
        require_device
        echo "== framework service view =="
        adb_cmd shell 'service check android.hardware.vibrator.IVibrator/default;
                       service check android.hardware.vibrator.IVibratorManager/default'
        adb_cmd shell 'cmd vibrator_manager list'
        adb_cmd shell 'dumpsys vibrator_manager | sed -n "/Vibrator (id=1)/,/^$/p"'
        echo "== play a framework haptic (CLICK) =="
        adb_cmd shell 'cmd vibrator_manager feedback -f 1'
        sleep 1
        adb_cmd shell 'dumpsys vibrator_manager | sed -n "/Recent vibrations:/,/^$/p" | head -12'
        echo "== HAL logs =="
        adb_cmd shell 'dmesg | grep -i nikel-vibrator | tail -20 || true'
        adb_cmd shell 'logcat -d -s nikel-vibrator:* 2>/dev/null | tail -20 || true'
        echo "The phone should have buzzed.  This path only works after a boot"
        echo "with the new HAL in the vendor ramdisk (gpu016)."
        ;;
    save-logs)
        require_device
        mkdir -p "$LOG_DIR"
        adb_cmd shell 'service list | grep -i vibrator' > "$LOG_DIR/service-list.txt" 2>&1 || true
        adb_cmd shell 'service check android.hardware.vibrator.IVibrator/default' \
            > "$LOG_DIR/service-check-ivibrator.txt" 2>&1 || true
        adb_cmd shell 'service check android.hardware.vibrator.IVibratorManager/default' \
            > "$LOG_DIR/service-check-manager.txt" 2>&1 || true
        adb_cmd shell 'dumpsys vibrator_manager' > "$LOG_DIR/dumpsys-vibrator_manager.txt" 2>&1 || true
        adb_cmd shell 'idlcli vibrator getCapabilities' > "$LOG_DIR/idlcli-capabilities.txt" 2>&1 || true
        adb_cmd shell 'cat /sys/class/timed_output/vibrator/enable' \
            > "$LOG_DIR/sysfs-enable.txt" 2>&1 || true
        adb_cmd shell 'dmesg' > "$LOG_DIR/dmesg.txt" 2>&1 || true
        adb_cmd shell 'logcat -d -s nikel-vibrator:*' > "$LOG_DIR/logcat-hal.txt" 2>&1 || true
        echo "deploy-test: logs in $LOG_DIR"
        ;;
    *)
        echo "usage: $0 {build|stage-gpu016|deploy-runtime|test-hal|test-framework|save-logs}" >&2
        exit 2
        ;;
esac
