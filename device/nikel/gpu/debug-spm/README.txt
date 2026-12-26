SPM/MFG debug helpers  (recovered from the handoff archive 2026-12-24)

Source of truth for the MT6797 stock MFG power state, written from earlier
vendor-informed debugging on this exact device:

    Known result: PWR_STATUS_2ND bit 12 sets, PWR_STATUS bit 12 does not.
    CONN power-up works through the same genpd driver.
    Stock active state has both bits set, MFG_PWR_CON=0xd, MFG_SRAM_CON=0xfc.

Current driver's healthy sequence on a working (BOE) unit, for comparison:

    mfg_async on: ctl=0xd  sram=0xf300ff st=0x2a00207c/0x2a00206c
    mfg before:   ctl=0x12 sram=0xf300ff st=0x2a00207c/0x2a00206c
    mfg on:       ctl=0xd  sram=0xf000fc st=0x2a00307c/0x2a00306c   <-- SUCCESS

ctl bit map (gki/drivers/pmdomain/mediatek/mtk-pm-domains.c:32-36)
    PWR_RST_B=0x01  PWR_ISO=0x02  PWR_ON=0x04  PWR_ON_2ND=0x08  PWR_CLK_DIS=0x10
so a correct "power on, waiting for ack" value is pre(0x12)|ON|ON_2ND = 0x1e,
and a correct "on" value is 0xd.  st/st2 bit 12 is the MFG power status.

Tools (static aarch64, need root + CONFIG_DEVMEM; read the .c before running):

  spmpeek2   Read-only dump: SPM 0x180/0x184, 0x334/0x338/0x33c, 0x340..0x34c,
             INFRA protect/LDO, MFGSYS 0x0/0x4/0xc/0x1c/0x180/0x184.
             Writes text to /data/local/tmp/spm.txt and /dev/kmsg.
             THIS IS THE SAFE ONE. Use it first on any failing unit.
  spmtest.c  Manual SPM test: async on, MFG with modes 1-4, optional restore.
  spmcoreoff.c  Powers the four MFG cores down first, then async + MFG.
             (Core-off is NOT the fix for the current -110 failure: the
             failing unit already has all four core bits clear.)
  spmsram2.c / spmsram3.c  Clear MFG SRAM PDN bits before MFG power-on.
             Per the vendor note these did NOT make PWR_STATUS bit 12 set.
  spmpcm.c   Stock-style SPM PCM init/reset.
             DO NOT RUN while Android is running; it hung the SoC. Reference only.
  spmcore.c  Powers async, MFG and the cores directly. Status inspection.

How to use on a failing unit (root shell, CONFIG_DEVMEM=y):

    adb push spmpeek2 /data/local/tmp/ && adb shell chmod 755 /data/local/tmp/spmpeek2
    adb shell /data/local/tmp/spmpeek2
    adb shell cat /data/local/tmp/spm.txt
    adb shell dmesg | grep -iE "spm|mfg|panic" | tail -50
