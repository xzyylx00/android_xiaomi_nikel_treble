#!/system/bin/sh
# On-device smoke test for the nikel consumer IR HAL.
#
# Run as root:
#   sh /data/local/tmp/ir/test-ir-device.sh \
#       /data/local/tmp/ir/nikel-ir-test-runtime [--long]
#
# It does not restart the framework.  It drives the HAL through AIDL and
# cross-checks the kernel driver's own timing statistics.  The IR LED is only
# on for the duration of the transmitted frames.
set -u

CLIENT=${1:-/data/local/tmp/ir/nikel-ir-test-runtime}
[ $# -gt 0 ] && shift
STATS=/sys/devices/platform/nikel-irtx/last_transmit
SERVICE=android.hardware.ir.IConsumerIr/default

FAILS=0
SKIPS=0

pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
skip() { echo "SKIP: $*"; SKIPS=$((SKIPS + 1)); }

echo "== /dev/irtx =="
if [ -c /dev/irtx ]; then
    pass "/dev/irtx exists"
    ls -l /dev/irtx
else
    fail "/dev/irtx missing (insmod nikel_irtx.ko)"
fi

echo
echo "== servicemanager =="
if service check "$SERVICE" 2>/dev/null | grep -q found; then
    pass "service $SERVICE registered"
else
    fail "service $SERVICE not registered"
fi

echo
echo "== kernel module =="
if grep -q '^nikel_irtx ' /proc/modules 2>/dev/null; then
    pass "nikel_irtx loaded"
    grep '^nikel_irtx ' /proc/modules
else
    fail "nikel_irtx not loaded"
fi

echo
echo "== AIDL client =="
if [ -x "$CLIENT" ]; then
    "$CLIENT" "$@"
    rc=$?
    if [ "$rc" -eq 0 ]; then
        pass "nikel-ir-test"
    else
        fail "nikel-ir-test exited $rc"
    fi
else
    fail "missing client $CLIENT"
fi

echo
echo "== driver timing stats =="
if [ -r "$STATS" ]; then
    cat "$STATS"
    CYCLES=$(sed -n 's/.*carrier_cycles=\([0-9][0-9]*\).*/\1/p' "$STATS")
    PERIOD_ERR=$(sed -n 's/^period_err_max_ns=//p' "$STATS")
    if [ -n "$CYCLES" ] && [ "$CYCLES" -gt 0 ] 2>/dev/null; then
        pass "driver reported $CYCLES carrier cycles"
    else
        fail "driver reported no carrier cycles"
    fi
    if [ -n "$PERIOD_ERR" ]; then
        echo "INFO: max carrier period error ${PERIOD_ERR} ns"
    fi
else
    fail "cannot read $STATS"
fi

echo
echo "== GPIO137 after transmit =="
# MODE register 0x300 + (137/8)*0x10 = 0x10005410, nibble (137%8)=1.
MODE_REG=$(devmem 0x10005410 2>/dev/null)
OUT_REG=$(devmem 0x10005140 2>/dev/null)
echo "GPIO mode reg: ${MODE_REG:-unreadable}"
echo "GPIO out  reg: ${OUT_REG:-unreadable}"
if [ -n "$MODE_REG" ]; then
    # Bits 4..7 must be 0 (plain GPIO) and bit 9 of the OUT register must be 0.
    MODE_VAL=${MODE_REG#0x}
    OUT_VAL=${OUT_REG#0x}
    MODE_NIBBLE=$(( (0x$MODE_VAL >> 4) & 0xf ))
    OUT_BIT=$(( (0x$OUT_VAL >> 9) & 1 ))
    if [ "$MODE_NIBBLE" -eq 0 ] && [ "$OUT_BIT" -eq 0 ]; then
        pass "pad left in GPIO mode, output low (LED off)"
    else
        fail "pad not cleaned up (mode=$MODE_NIBBLE out=$OUT_BIT)"
    fi
else
    skip "GPIO registers not readable"
fi

echo
echo "RESULT: $([ "$FAILS" -eq 0 ] && echo PASS || echo FAIL) ($FAILS failures, $SKIPS skips)"
[ "$FAILS" -eq 0 ]
