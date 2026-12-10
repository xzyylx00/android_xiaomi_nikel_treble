#!/system/bin/sh
# nikel: the GSI boots from a chroot/initramfs and init's "on init" storage
# mkdirs run in a different mount namespace than the one vold and zygote use.
# As a result /mnt/expand, /mnt/runtime, /mnt/pass_through and a writable
# /mnt do not exist in vold's namespace; vold cannot mount the FUSE emulated
# volume and MediaStore has no external_primary, so photos/videos cannot be
# saved.
#
# Enter vold's namespace and reproduce the stock init.rc storage tree there.
# The overlay is remounted rw first; if that is not enough (the service
# namespace has a read-only bootstrap root), fall back to a tmpfs /mnt plus
# the installer/androidwritable binds zygote needs.

VLOG=/dev/kmsg
log() { echo "nikel-storage-ns: $*" > $VLOG 2>/dev/null; }

[ "$(getprop nikel.storage_ns.done 2>/dev/null)" = "1" ] && exit 0

i=0
while [ -z "$(pidof vold)" ] && [ $i -lt 100 ]; do
	sleep 0.1
	i=$((i + 1))
done
V=$(pidof vold)
[ -n "$V" ] || { log "vold not running"; exit 0; }
log "vold pid $V"

nsenter -t "$V" -m -- mount -o rw,remount / >/dev/null 2>&1
nsenter -t "$V" -m -- mount -o rw,remount /storage >/dev/null 2>&1

nsenter -t "$V" -m -- mkdir -p \
	/mnt/expand /mnt/asec /mnt/obb /mnt/media_rw /mnt/secure \
	/mnt/runtime/default /mnt/runtime/read /mnt/runtime/write /mnt/runtime/full \
	/mnt/pass_through/0 /mnt/user/0/emulated /mnt/installer /mnt/androidwritable \
	>/dev/null 2>&1

if ! nsenter -t "$V" -m -- touch /mnt/expand/.w >/dev/null 2>&1; then
	log "overlay /mnt not writable; using tmpfs"
	# Stage the cust/vendor mounts before the tmpfs hides them.
	nsenter -t "$V" -m -- mkdir -p /data/local/tmp/.ns-stage/cust \
		/data/local/tmp/.ns-stage/vendor >/dev/null 2>&1
	nsenter -t "$V" -m -- mount --bind /mnt/cust \
		/data/local/tmp/.ns-stage/cust >/dev/null 2>&1
	nsenter -t "$V" -m -- mount --rbind /mnt/vendor \
		/data/local/tmp/.ns-stage/vendor >/dev/null 2>&1
	nsenter -t "$V" -m -- mount -t tmpfs tmpfs /mnt -o mode=0755 \
		>/dev/null 2>&1
	nsenter -t "$V" -m -- mkdir -p \
		/mnt/expand /mnt/asec /mnt/obb /mnt/media_rw /mnt/secure \
		/mnt/runtime/default /mnt/runtime/read /mnt/runtime/write \
		/mnt/runtime/full /mnt/pass_through/0 /mnt/user/0/emulated \
		/mnt/installer /mnt/androidwritable /mnt/cust /mnt/vendor \
		>/dev/null 2>&1
	nsenter -t "$V" -m -- mount --bind /mnt/user /mnt/installer \
		>/dev/null 2>&1
	nsenter -t "$V" -m -- mount --bind /mnt/user /mnt/androidwritable \
		>/dev/null 2>&1
	nsenter -t "$V" -m -- mount --bind /data/local/tmp/.ns-stage/cust \
		/mnt/cust >/dev/null 2>&1
	nsenter -t "$V" -m -- mount --rbind /data/local/tmp/.ns-stage/vendor \
		/mnt/vendor >/dev/null 2>&1
else
	nsenter -t "$V" -m -- rm /mnt/expand/.w >/dev/null 2>&1
fi

# Settings/zygote expect these to be traversable; stock init.rc modes.
nsenter -t "$V" -m -- chmod 0700 /mnt/pass_through /mnt/runtime >/dev/null 2>&1
nsenter -t "$V" -m -- chmod 0710 /mnt/pass_through/0 >/dev/null 2>&1
nsenter -t "$V" -m -- chmod 0755 /mnt/runtime/default /mnt/runtime/read \
	/mnt/runtime/write /mnt/runtime/full >/dev/null 2>&1

nsenter -t "$V" -m -- sh -c \
	'ls -ld /mnt/expand /mnt/runtime /mnt/pass_through /mnt/user/0/emulated 2>&1' \
	>> $VLOG 2>/dev/null

setprop nikel.storage_ns.done 1
log "done"
