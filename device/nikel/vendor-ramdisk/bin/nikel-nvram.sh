#!/system/bin/sh
# Stock MT6797 nvdata layout:
#   /dev/block/by-name/nvdata is mounted rw at /nvdata,
#   /data/nvram is a symlink to /nvdata.
# The GSI does not know this partition and mounts nothing at /nvdata, so the
# libnvram/NVRAM userspace only saw an empty /data/nvram skeleton (which made
# the modem assert in nvram_io.c after the CCCI FS proxy read nothing).
#
# Do the stock setup here before the NVRAM daemon and modem stack start, then
# copy the factory BT/WiFi identity to /vendor/firmware (the original purpose
# of this script).

KLOG=/dev/kmsg
SRC_DIR=APCFG/APRDEB
DST=/vendor/firmware
NVPART=/dev/block/by-name/nvdata
NVDATA=/nvdata
NVLINK=/data/nvram

log() {
    printf 'nikel-nvram: %s\n' "$*" > "$KLOG" 2>/dev/null
}

# 1. mount nvdata rw at /nvdata (stock mount point)
mkdir -p "$NVDATA" 2>/dev/null
if ! grep -q " $NVDATA " /proc/mounts 2>/dev/null; then
    if [ -e "$NVPART" ]; then
        if mount -t ext4 -o rw,nosuid,nodev,noatime "$NVPART" "$NVDATA" 2>/dev/null \
           || mount -o rw "$NVPART" "$NVDATA" 2>/dev/null; then
            log "mounted nvdata rw at $NVDATA"
        else
            log "nvdata mount at $NVDATA failed"
        fi
    else
        log "nvdata device missing"
    fi
else
    log "nvdata already mounted at $NVDATA"
fi

# 2. /data/nvram must point at the nvdata partition (stock: symlink).
#    If an old real directory is there, move it aside once.
if [ -e "$NVLINK" ] && [ ! -L "$NVLINK" ]; then
    rm -rf "$NVLINK.old" 2>/dev/null
    mv "$NVLINK" "$NVLINK.old" 2>/dev/null
    log "moved old /data/nvram directory aside"
fi
if [ ! -L "$NVLINK" ]; then
    ln -s "$NVDATA" "$NVLINK" 2>/dev/null
    log "linked $NVLINK -> $NVDATA"
fi

# 2b. protect_f / protect_s (stock fstab.mt6797: protect1/protect2 -> ext4).
#     ccci_fsd resolves ST33A004/ST33B004 and the MD's SIM data under
#     /protect_f/md and /protect_s/md; without these mounts it gets ENOENT and
#     the MD asserts in nvram_io.c:1261 as soon as it tries to bring up the
#     radio (AT+CFUN=1).
for pair in protect1:/protect_f protect2:/protect_s; do
    dev=${pair%%:*}
    mnt=${pair##*:}
    mkdir -p "$mnt" 2>/dev/null
    if grep -q " $mnt " /proc/mounts 2>/dev/null; then
        log "$mnt already mounted"
        continue
    fi
    if [ -e "/dev/block/by-name/$dev" ] && \
       mount -t ext4 -o rw,nosuid,nodev,noatime "/dev/block/by-name/$dev" "$mnt" 2>/dev/null; then
        log "mounted $dev at $mnt"
    else
        log "$dev mount at $mnt failed"
    fi
    chown system system "$mnt" 2>/dev/null
    chmod 0770 "$mnt" 2>/dev/null
done

# 3. ownership and media mount point (from stock init.mt6797.rc)
chown root system "$NVDATA" 2>/dev/null
chmod 0771 "$NVDATA" 2>/dev/null
mkdir -p "$NVDATA/media" 2>/dev/null
chown media audio "$NVDATA/media" 2>/dev/null
chmod 0771 "$NVDATA/media" 2>/dev/null

# 4. factory BT/WiFi identity -> /vendor/firmware
mkdir -p "$DST" 2>/dev/null
copied=0
for f in BT_Addr WIFI WIFI_CUSTOM; do
    src="$NVDATA/$SRC_DIR/$f"
    if [ ! -r "$src" ]; then
        log "missing $f"
        continue
    fi
    if cp -f "$src" "$DST/$f" 2>/dev/null; then
        chmod 0644 "$DST/$f" 2>/dev/null
        copied=$((copied + 1))
        log "copied $f"
    else
        log "copy $f failed"
    fi
done
log "done copied=$copied to $DST"
exit 0
