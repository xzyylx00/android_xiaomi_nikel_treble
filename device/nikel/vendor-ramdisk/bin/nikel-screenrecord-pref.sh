#!/system/bin/sh
# The stock MT6797 has no usable HEVC encoder (the OMX HEVC encoder is not
# exposed and c2.android.hevc.encoder is capped at 512x512).  SystemUI's
# screen recorder defaults to HEVC, so its MediaRecorder prepare() fails with
# BAD_VALUE before recording starts.  Force the persisted preference to AVC
# once SystemUI has created its shared preferences, and restart SystemUI only
# when the value actually changes.  The write goes through the existing inode
# so ownership, mode and SELinux label stay intact.
P=/data/user_de/0/com.android.systemui/shared_prefs/com.android.systemui.xml
i=0
while [ ! -f "$P" ] && [ "$i" -lt 60 ]; do
	sleep 1
	i=$((i + 1))
done
[ -f "$P" ] || exit 0
orig=$(cat "$P")
if printf '%s\n' "$orig" | grep -q 'name="screenrecord_use_hevc"'; then
	new=$(printf '%s\n' "$orig" | sed 's/name="screenrecord_use_hevc" value="1"/name="screenrecord_use_hevc" value="0"/')
else
	new=$(printf '%s\n' "$orig" | sed 's#</map>#    <int name="screenrecord_use_hevc" value="0" />\n</map>#')
fi
[ "$new" = "$orig" ] && exit 0
TMP=/data/local/tmp/nikel-sysui-prefs.tmp
printf '%s\n' "$new" > "$TMP"
cat "$TMP" > "$P"
rm -f "$TMP"
sync
killall com.android.systemui 2>/dev/null
exit 0
