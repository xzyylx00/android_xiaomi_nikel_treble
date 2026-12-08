#!/system/bin/sh
# nikel-freezer-guard
#
# Keep system_server out of the cgroup v2 freezer and persistently disable
# Android's cached-app freezer.
#
# Why: on this GSI the cached-app freezer can install the per-process "Frozen"
# task profile on system_server (uid 1000).  system_server is not a legal
# freezer target: OomAdjuster.getFreezePolicy() only returns true when
#   curAdj >= ProcessList.FREEZER_CUTOFF_ADJ  (== CACHED_APP_MIN_ADJ == 900)
# while system_server runs at oom_score_adj -900/-800.  The kernel, however,
# only sees cgroup.freeze; it puts every thread of the cgroup in
# do_freezer_trap and the system never reaches sys.boot_completed=1.
#
# Android 15 does not read ro.cached_apps_freezer any more.  The authoritative
# switch is Settings.Global.cached_apps_freezer ("disabled"), which
# CachedAppOptimizer.updateUseFreezer() checks before DeviceConfig, and it is
# observed live through a ContentObserver.
#
# Timing: the main loop starts unfreezing immediately and never waits for
# cgroups or SettingsProvider.  The settings write/read runs in a background
# child with a bounded timeout, so a blocked binder call cannot delay the
# unfreeze cadence.  The guard is started from
# /vendor/etc/init/hw/init.mt6797.rc (imported directly by init.rc) at the
# early "on init" trigger, before zygote starts system_server.
#
# Idempotent: a pid lock prevents duplicate instances.  On later boots the
# setting is already present; the guard clears system_server once, waits out
# the 60 s freezer-message grace period and exits.

KMSG=/dev/kmsg
log() { echo "nikel-freezer-guard: $*" > "$KMSG" 2>/dev/null; }

# A frozen system_server makes `settings` block in binder; bound every call.
if command -v timeout >/dev/null 2>&1; then
    TO="timeout 8"
else
    TO=""
fi

LOCK=/dev/nikel-freezer-guard.pid
FLAG=/dev/nikel-freezer.disabled

# Idempotent start: a second `start` (late vendor rc, retry) must not create
# a second unfreeze loop.
if [ -e "$LOCK" ]; then
    old=$(cat "$LOCK" 2>/dev/null)
    if [ -n "$old" ] && kill -0 "$old" 2>/dev/null; then
        log "already running as pid $old; exiting"
        exit 0
    fi
fi
echo $$ > "$LOCK"
trap 'rm -f "$LOCK"' EXIT INT TERM
rm -f "$FLAG"

log "starting (pid $$)"

unfreeze_system_server() {
    p=$(pidof system_server 2>/dev/null)
    [ -n "$p" ] || return 0
    for f in /sys/fs/cgroup/uid_*/pid_"$p"/cgroup.freeze; do
        [ -e "$f" ] || continue
        v=$(cat "$f" 2>/dev/null)
        if [ "$v" != "0" ]; then
            echo 0 > "$f" 2>/dev/null && \
                log "unfroze system_server pid $p ($f was $v)"
        fi
    done
}

# Runs in a child.  Never let the parent's unfreeze loop wait on binder or
# on SettingsProvider.  The flag file is the only synchronization.
settings_loop() {
    trap - EXIT INT TERM
    n=0
    while [ "$n" -lt 1800 ]; do
        $TO settings put global cached_apps_freezer disabled >/dev/null 2>&1
        cur=$($TO settings get global cached_apps_freezer 2>/dev/null)
        if [ "$cur" = "disabled" ]; then
            : > "$FLAG"
            log "cached_apps_freezer=disabled (boot_completed=$(getprop sys.boot_completed))"
            return 0
        fi
        sleep 5
        n=$((n + 5))
    done
    return 1
}

settings_loop &
SW=$!

disabled=0
i=0
while [ "$i" -lt 1800 ]; do
    # Unfreeze first, every second, even before cgroups or Settings exist.
    unfreeze_system_server

    if [ -e "$FLAG" ]; then
        disabled=1
        break
    fi

    # If the settings child died without confirming, restart it.  Its calls
    # are bounded; the main loop is never blocked by them.
    if [ -n "$SW" ] && ! kill -0 "$SW" 2>/dev/null; then
        settings_loop &
        SW=$!
    fi

    # If the setting cannot be written, keep guarding while boot is
    # incomplete rather than exiting and leaving a possible freeze unhandled.
    if [ "$(getprop sys.boot_completed)" = "1" ] && [ $((i % 60)) -eq 59 ]; then
        log "boot_completed=1 but setting not applied; stopping best-effort guard"
        break
    fi

    sleep 1
    i=$((i + 1))
done

# Stop the settings child; timeout bounds any call already in flight.
if [ -n "$SW" ]; then
    kill "$SW" 2>/dev/null
    wait "$SW" 2>/dev/null
fi

# useFreezer()==false does not cancel SET_FROZEN_PROCESS_MSG messages that are
# already queued in CachedAppOptimizer's FreezeHandler.  Keep clearing
# system_server's cgroup through the boot-time grace window.
if [ "$disabled" = "1" ]; then
    j=0
    while [ "$j" -lt 60 ]; do
        unfreeze_system_server
        sleep 1
        j=$((j + 1))
    done
fi

unfreeze_system_server
log "done after ${i}s (cached_apps_freezer=$($TO settings get global cached_apps_freezer 2>/dev/null) boot_completed=$(getprop sys.boot_completed))"
exit 0
