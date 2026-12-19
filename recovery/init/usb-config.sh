#!/system/bin/sh
# Configure the configfs USB gadget for what sys.usb.config asks for.
# Skyward sets it to adb, mtp, mtp,adb or none; init runs this script on
# every change. adb is started and stopped through sys.usb.adbd, which
# init's property rules turn into starting and stopping the adbd service.

C=/sys/kernel/config/usb_gadget/g1
L=$C/configs/b.1
F=$C/functions
UDC=11271000.usb
LOCK=/tmp/usb-config.lock
BB=/sbin/busybox
RP=/system/bin/resetprop
KMSG=/dev/kmsg

log() { echo "usb-config: $*" > $KMSG 2>/dev/null; }
prop() { $RP "$1" 2>/dev/null; }
setp() { $RP "$1" "$2" >/dev/null 2>&1; }
wait_prop() {
  i=0
  while [ "$(prop "$1")" != "$2" ]; do
    i=$((i+1))
    [ $i -ge "$3" ] && return 1
    $BB sleep 0.05
  done
  return 0
}

apply() {
cfg="$1"
want_adb=0; want_mtp=0
case "$cfg" in
  adb) want_adb=1 ;;
  mtp) want_mtp=1 ;;
  mtp,adb|adb,mtp) want_adb=1; want_mtp=1 ;;
  none|"") ;;
  *) log "unsupported config '$cfg'" ;;
esac
want_n=$((want_adb + want_mtp))
log "config '$cfg' -> adb=$want_adb mtp=$want_mtp"

# Take the port down and unlink its functions before changing them.
if [ -e "$C/UDC" ]; then echo none > "$C/UDC" 2>/dev/null; fi
$BB rm -f "$L/f1" "$L/f2" "$L/f3" "$L/f4" 2>/dev/null

# adb: make sure adbd writes its descriptors, or is gone when not wanted.
if [ "$want_adb" -eq 1 ]; then
  if [ "$(prop init.svc.adbd)" != "running" ]; then
    setp sys.usb.ffs.ready 0
    setp sys.usb.adbd 1
  fi
  if ! wait_prop sys.usb.ffs.ready 1 100; then
    log "adbd did not write its descriptors (init.svc.adbd=$(prop init.svc.adbd))"
  fi
else
  setp sys.usb.adbd 0
  i=0
  while :; do
    s=$(prop init.svc.adbd)
    [ -z "$s" ] || [ "$s" = "stopped" ] && break
    i=$((i+1)); [ $i -ge 100 ] && break; $BB sleep 0.05
  done
  setp sys.usb.ffs.ready 0
fi

# mtp: Skyward's MTP service writes the descriptors and sets this property.
if [ "$want_mtp" -eq 1 ]; then
  if ! wait_prop sys.usb.ffs.mtp.ready 1 100; then
    log "the MTP service did not write its descriptors"
  fi
fi

# Link the functions the config asks for, then bind the port.
n=0
if [ "$want_mtp" -eq 1 ] && [ "$(prop sys.usb.ffs.mtp.ready)" = "1" ]; then
  n=$((n+1)); $BB ln -s "$F/ffs.mtp" "$L/f$n" 2>/dev/null
fi
if [ "$want_adb" -eq 1 ] && [ "$(prop sys.usb.ffs.ready)" = "1" ]; then
  n=$((n+1)); $BB ln -s "$F/ffs.adb" "$L/f$n" 2>/dev/null
fi
if [ "$n" -gt 0 ] && [ "$n" -eq "$want_n" ]; then
  echo "$UDC" > "$C/UDC" 2>/dev/null
  bound=$($BB cat $C/UDC 2>/dev/null)
fi

if [ "$cfg" = "none" ]; then
  setp sys.usb.state none
elif [ "$n" -gt 0 ] && [ "$n" -eq "$want_n" ] && [ "$bound" = "$UDC" ]; then
  setp sys.usb.state "$cfg"
  log "bound $cfg (functions=$n)"
else
  log "could not bind '$cfg' (functions=$n/$want_n, bound='$bound')"
  setp sys.usb.state none
fi
}

# init's exec waits for the program it runs to end, so the property triggers
# that start and stop adbd cannot run while an exec script is still going.
# This is a service of its own instead; it polls sys.usb.config and applies
# each change while init stays free to act on sys.usb.adbd.
applied=""
while :; do
  cfg=$(prop sys.usb.config)
  [ -z "$cfg" ] && cfg=none
  if [ "$cfg" != "$applied" ]; then
    apply "$cfg"
    applied="$cfg"
  fi
  $BB sleep 0.1
done
