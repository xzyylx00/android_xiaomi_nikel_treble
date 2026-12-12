#!/usr/bin/env bash
#
# Reversibly install the RGBA Codec2 AVC/HEVC decoders on a running device.
#
# The libraries are bind-mounted over their media.swcodec APEX paths and the
# codec service is restarted.  Nothing is written to /system, /vendor or the
# boot ramdisk; `rollback` removes the mounts and restarts the stock service.
#
# This is a *test* deployment for the current boot only.  For a boot-persistent
# deployment see README.md ("Boot deployment").
#
# Usage:
#   ./deploy-swcodec.sh                 # deploy every out/libcodec2_soft_*dec.so
#   ./deploy-swcodec.sh rollback        # unbind + restart media.swcodec
#   ./deploy-swcodec.sh status          # mount + hash state
#
# Environment:
#   NIKEL_SWCODEC_OUT   directory holding the built libraries (default ./out)
#   NIKEL_SWCODEC_LIBS  space-separated library names to install
#
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
OUT=${NIKEL_SWCODEC_OUT:-"$HERE/out"}
APEX_LIB=/apex/com.android.media.swcodec/lib64
SERVICE=media.swcodec

libs() {
    if [ -n "${NIKEL_SWCODEC_LIBS:-}" ]; then
        echo "$NIKEL_SWCODEC_LIBS"
    else
        ( cd "$OUT" && ls libcodec2_soft_*dec.so 2>/dev/null )
    fi
}

adb_root() {
    if [ "$(adb shell id -u 2>/dev/null | tr -d '\r')" = "0" ]; then
        return 0
    fi
    echo "deploy-swcodec: requesting adb root" >&2
    adb root >/dev/null 2>&1 || true
    for _ in $(seq 1 40); do
        [ "$(adb shell id -u 2>/dev/null | tr -d '\r')" = "0" ] && return 0
        sleep 0.5
    done
    # adbd restarting as root can leave the host server talking to the old
    # adbd instance ("device offline"); one server restart is usually enough.
    echo "deploy-swcodec: adbd did not come back as root, restarting adb server" >&2
    adb kill-server >/dev/null 2>&1 || true
    sleep 1
    adb start-server >/dev/null 2>&1 || true
    for _ in $(seq 1 40); do
        [ "$(adb shell id -u 2>/dev/null | tr -d '\r')" = "0" ] && return 0
        sleep 0.5
    done
    echo "deploy-swcodec: adb root failed; re-plug USB (or reset the USB" >&2
    echo "  device) and retry. Do not continue without root." >&2
    return 1
}

status() {
    local l
    for l in $(libs); do
        adb shell "mount | grep -F '$APEX_LIB/$l' || true; sha256sum '$APEX_LIB/$l'"
    done
    adb shell "getprop init.svc.$SERVICE"
}

rollback() {
    adb_root
    adb shell "stop $SERVICE || true"
    local l
    for l in $(libs); do
        adb shell "umount '$APEX_LIB/$l' 2>/dev/null || true"
    done
    adb shell "start $SERVICE"
    sleep 1
    status
}

deploy() {
    local l missing=0
    for l in $(libs); do
        [ -f "$OUT/$l" ] || { echo "missing $OUT/$l (run ./build-swcodec.sh)" >&2; missing=1; }
    done
    [ "$missing" = 0 ] || exit 1

    adb_root
    # Unmount first: a bind mount pins the old inode and mediaswcodec keeps the
    # library mapped, so an in-place push or umount of a live library fails.
    adb shell "stop $SERVICE || true"
    for l in $(libs); do
        adb shell "umount '$APEX_LIB/$l' 2>/dev/null || true"
    done
    for l in $(libs); do
        adb push "$OUT/$l" "/data/local/tmp/$l.rgba.so" >/dev/null
        adb shell "chmod 644 /data/local/tmp/$l.rgba.so"
        adb shell "mount -o bind /data/local/tmp/$l.rgba.so '$APEX_LIB/$l'"
    done
    adb shell "start $SERVICE"
    sleep 1

    local want got failed=0
    for l in $(libs); do
        want=$(sha256sum "$OUT/$l" | cut -d' ' -f1)
        got=$(adb shell "sha256sum '$APEX_LIB/$l'" | cut -d' ' -f1 | tr -d '\r')
        if [ "$want" != "$got" ]; then
            echo "deploy-swcodec: $l hash mismatch ($want != $got)" >&2
            failed=1
        else
            echo "deploy-swcodec: installed $l $want"
        fi
    done
    if [ "$failed" != 0 ]; then
        rollback
        exit 1
    fi
    status
}

case "${1:-deploy}" in
    deploy) deploy ;;
    rollback) rollback ;;
    status) status ;;
    *) echo "usage: $0 [deploy|rollback|status]" >&2; exit 2 ;;
esac
