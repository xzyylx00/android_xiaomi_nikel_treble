#!/system/bin/sh
# Load the MediaTek CCCI modem stack + stock modem userspace on demand.
#
# The 3.18 CCCI driver port (nikel_ccci_util.ko + nikel_ccci.ko) is untested
# on hardware, so it is deliberately NOT loaded at boot: a bad first bring-up
# must not take the whole boot down.  Run this when the base system is up:
#
#   setprop nikel.modem.load 1
#
# (or, from a root shell: sh /vendor/bin/nikel-modem-load.sh)
#
# What it does:
#   1. points the firmware loader at /vendor/firmware;
#   2. insmod nikel_ccci_util.ko, then nikel_ccci.ko (load order matters:
#      nikel_ccci imports the ccci_util API);
#   3. starts the stock MediaTek daemons (NVRAM server, CCCI FS proxy and
#      ccci_mdinit, which boots MD1 from /vendor/firmware/modem_1_*.img);
#   4. starts the Android 15 AIDL radio HAL, which then reports the real
#      modem state to the telephony framework.
#
# Unload (only safe when the daemons are stopped):
#   stop vendor.radio-hal-nikel ccci_mdinit ccci_fsd \
#        nvram_daemon nvram_agent_binder
#   rmmod nikel_ccci; rmmod nikel_ccci_util

KLOG=/dev/kmsg
INSMOD=${INSMOD:-insmod}

log() {
    printf 'nikel-modem: %s\n' "$*" > "$KLOG"
}

log "NIKEL_MODEM_LOAD_START"

# The CCCI util calls request_firmware("modem_1_ulwctg_n.img") and the
# Android firmware_class search path is unset by default.
if [ -e /sys/module/firmware_class/parameters/path ]; then
    echo -n /vendor/firmware > /sys/module/firmware_class/parameters/path
    log "FIRMWARE_PATH $(cat /sys/module/firmware_class/parameters/path)"
else
    log "FIRMWARE_PATH sysfs entry missing"
fi

rc=0
for m in nikel_otp nikel_ccci_util nikel_ccci; do
    log "LOADING $m"
    "$INSMOD" "/vendor/lib/modules/$m.ko"
    rc=$?
    log "$m rc=$rc"
    if [ "$rc" -ne 0 ]; then
        log "NIKEL_MODEM_LOAD_STOPPED module=$m rc=$rc"
        exit "$rc"
    fi
done

# /dev/ccci_* are created by the modules; give ueventd a moment.
sleep 1
log "DEVICES $(ls /dev | grep -c ccci)"

# Stock MTK userspace: NVRAM server first (libnvram restores /data/nvram from
# the nvdata partition), then the CCCI FS proxy, then the MD1 boot daemon.
start nvram_daemon
sleep 1
start ccci_fsd
sleep 1
start ccci_mdinit

# The AIDL radio HAL registers the 7 Android 15 radio services; RIL.java
# binds them as soon as they appear.
start vendor.radio-hal-nikel

log "NIKEL_MODEM_LOAD_DONE"
exit 0
