#!/system/bin/sh
/sbin/adbd --device_banner=recovery >/dev/kmsg 2>&1
echo "ADBD-WRAPPER-EXIT $?" >/dev/kmsg
