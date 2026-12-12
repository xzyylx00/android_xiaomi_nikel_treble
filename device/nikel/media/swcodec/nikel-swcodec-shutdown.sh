#!/system/bin/sh
# Remove the nikel-swcodec bind mounts during shutdown.
#
# init's "on shutdown" stops media/media.swcodec before calling this helper.
# Wait (briefly) for them to exit, then unmount the 32-bit mapper file bind
# and the two media.swcodec APEX file binds.  Without this, apexd cannot
# unmount the media.swcodec APEX and reboot/poweroff can stall.
#
# Logs to /dev/kmsg so the result is visible in pstore/TWRP after a reboot.

log() {
    echo "NIKEL_SWCODEC_SHUTDOWN: $*" > /dev/kmsg 2>/dev/null
}

stop media 2>/dev/null
stop media.swcodec 2>/dev/null

i=0
while [ "$i" -lt 10 ]; do
    m=$(getprop init.svc.media 2>/dev/null)
    s=$(getprop init.svc.media.swcodec 2>/dev/null)
    [ "$m" != "running" ] && [ "$m" != "restarting" ] && \
        [ "$s" != "running" ] && [ "$s" != "restarting" ] && break
    sleep 1
    i=$((i + 1))
done
log "services media=$(getprop init.svc.media 2>/dev/null) swcodec=$(getprop init.svc.media.swcodec 2>/dev/null)"

umount_retry() {
    path=$1
    name=$2
    n=0
    while [ "$n" -lt 5 ]; do
        if ! grep -qF " $path " /proc/mounts 2>/dev/null; then
            log "umount $name not-mounted"
            return 0
        fi
        if umount "$path" 2>/dev/null; then
            log "umount $name ok"
            return 0
        fi
        sleep 1
        n=$((n + 1))
    done
    log "umount $name FAILED"
    return 1
}

rc=0
umount_retry /vendor/lib/hw/mapper.nikel.so mapper || rc=1
umount_retry /apex/com.android.media.swcodec/lib64/libcodec2_soft_avcdec.so avc || rc=1
umount_retry /apex/com.android.media.swcodec/lib64/libcodec2_soft_hevcdec.so hevc || rc=1
log "done rc=$rc"
exit "$rc"
