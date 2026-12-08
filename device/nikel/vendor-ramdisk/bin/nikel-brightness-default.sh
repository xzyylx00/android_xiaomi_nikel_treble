#!/system/bin/sh
# nikel-brightness-default.sh - one-shot repair of a stored 1/255 brightness.
#
# Android's own default is def_screen_brightness = 102 (40%).  Images built
# before the panel backlight control worked can have Settings.System.
# SCREEN_BRIGHTNESS = 1..5 in /data, which the framework will faithfully
# apply on every boot and leave the panel almost dark.
#
# Repair only such an obviously broken value and only once, so a real user
# choice (including a deliberately dim setting) is never overwritten on later
# boots.  This edits the framework setting, not /sys/class/backlight; the
# normal DisplayPowerController -> Lights HAL path applies it.

MARKER=/data/misc/nikel/brightness-default-v1
[ -e "$MARKER" ] && exit 0

mkdir -p /data/misc/nikel
value=$(settings get system screen_brightness 2>/dev/null)
case "$value" in
	''|*[!0-9]*) value=0 ;;
esac

if [ "$value" -lt 20 ]; then
	settings put system screen_brightness 102
	log -t nikel-brightness "default brightness 102 (was $value)"
fi

touch "$MARKER"
