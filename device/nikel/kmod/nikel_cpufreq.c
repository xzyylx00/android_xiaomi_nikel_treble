// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_cpufreq - conservative fixed-OPP clock switch for MT6797 (nikel)
 *
 * The GKI 6.6 image has no CPU DVFS: the A53 clusters keep the ARMPLL
 * settings programmed by LK, and the A72 cluster keeps the big-PLL value
 * set before the secure world took over.
 *
 * This module exposes the live clocks, the vendor DDS/posdiv math and a
 * small set of conservative OPPs.  It is READ-ONLY by default.
 *
 * VPROC access (the reason this module has two backends)
 * -----------------------------------------------------
 * The A53/CCI rail is DA9214 BUCKA (register 0xD7); the A72 pair is
 * DA9214 BUCKB (0xD9).  The chip is present on vendor i2c6 (Linux i2c-2,
 * i2c@1100e000, GPIO151/152).  On this board the mainline i2c-mt65xx
 * controller returns 0x00 for every DA9214 read even though the transfer
 * ACKs, while a GPIO bit-bang on the same pads reads real registers
 * (PAGE_CON=0x80, STATUS_A=0x03, STATUS_B=0xc1, BUCKB=0x46).  The bus is
 * therefore probed at load:
 *
 *   i2c   - if a raw i2c_transfer read returns plausible DA9214 data
 *           (e.g. after the DT is switched to the vendor 3.4 MHz HS
 *           push-pull configuration);
 *   gpio  - otherwise, the proven bit-bang sequence from init-probe.c;
 *   none  - no usable rail.  Up-clocks are then refused; down-clocks and
 *           the register dump still work (safe fallback).
 *
 * Voltage is always read back and compared before a PLL is touched.
 *
 * A72 / big cluster
 * -----------------
 * The big ARMPLL is not at 0x1001A234 (that is ARMPLL3, a different
 * clock).  It lives at 0x102224a0/0x102224a4 behind MediaTek ATF, so it
 * is only reachable with the vendor IDVFS SMCs:
 *
 *   0xC200035F  read(addr)                 (legacy IDVFS read)
 *   0xC20003B8  set PLL output frequency   (MHz, posdiv applied by ATF)
 *
 * The module reads the current big-PLL rate through the SMC, raises
 * BUCKB if needed, then runs the vendor mux/relock dance:
 * CLK_MISC_CFG_0 /8 -> B mux MAINPLL -> SMC setfreq -> B mux ARMPLL.
 * Only the vendor FY frequencies are exposed and the first version caps
 * the pair at 1.781 GHz / 1.07 V.  Anything above that needs the higher
 * 1.14-1.20 V OPPs and is deliberately not enabled.
 *
 * Interface (/sys/kernel/nikel-cpufreq/):
 *   state          read-only hardware/plan/backend dump
 *   available      read-only OPP table
 *   plan           read-only computed register values
 *   cur_ll_khz     decoded LL clock
 *   cur_l_khz      decoded L clock
 *   cur_b_mhz      decoded A72 clock (SMC, -1 if unavailable)
 *   mode           rw: "readonly" (default) or an OPP name
 *   allow_apply    rw: 0/1 safety gate, default 0
 *   allow_big      rw: 0/1 one-shot A72 gate, default 0
 *   restore        wo: restore the saved PLL values
 *   vproc_probe    read-only DA9214 read attempt results (both backends)
 *   vproc_mv       last BUCKA (A53/CCI) voltage or -1
 *   vproc_b_mv     last BUCKB (A72) voltage or -1
 */

#include <linux/module.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/string.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/mutex.h>
#include <linux/i2c.h>
#include <linux/err.h>
#include <linux/bitops.h>
#include <linux/kstrtox.h>
#include <linux/irqflags.h>
#include <linux/math.h>
#include <linux/arm-smccc.h>
#include <linux/cpu.h>

#define TOPCKGEN_PHYS		0x10000000
#define TOPCKGEN_SIZE		0x1000
#define ARMPLL_PHYS		0x1001A000
#define ARMPLL_SIZE		0x1000
#define APMIXED_PHYS		0x1000C000
#define APMIXED_SIZE		0x1000
#define GPIO_PHYS		0x10005000
#define GPIO_SIZE		0x1000
/*
 * Vendor mt_cpufreq.c only uses 0xF0001000 in its non-OF fallback; the
 * DT (infracfg_ao@10001000) and the OF path use 0x10001000.  0xF0001000 is
 * inside System RAM on this board, so ioremap() warns and the mapping must
 * not be used.
 */
#define INFRACFG_AO_PHYS	0x10001000
#define INFRACFG_AO_SIZE	0x1000

/* TOPCKGEN */
#define CLK_MISC_CFG_0		0x104

/* ARMPLL */
#define ARMCAXPLL0_CON0		0x200
#define ARMCAXPLL0_CON1		0x204
#define ARMCAXPLL0_CON2		0x208
#define ARMCAXPLL1_CON0		0x210
#define ARMCAXPLL1_CON1		0x214
#define ARMCAXPLL1_CON2		0x218
#define ARMCAXPLL2_CON1		0x224
#define ARMPLLDIV_MUXSEL	0x270
#define ARMPLLDIV_CKDIV		0x274

/* APMIXED main PLL */
#define MAINPLL_CON0		0x220
#define MAINPLL_CON1		0x224
#define MAINPLL_PWR		0x22C

/* DA9214 */
#define DA9214_ADDR		0x68
#define DA9214_WRITE_ADDR	0xD0
#define DA9214_READ_ADDR	0xD1
#define DA9214_REG_PAGE		0x00
#define DA9214_REG_STATUS_A	0x50
#define DA9214_REG_STATUS_B	0x51
#define DA9214_REG_BUCKA_CONT	0x5D
#define DA9214_REG_BUCKB_CONT	0x5E
#define DA9214_REG_BUCKA	0xD7
#define DA9214_REG_BUCKB	0xD9

#define DA9214_VSEL_MIN_MV	300
#define DA9214_VSEL_STEP_MV	10
#define DA9214_VSEL_MAX		127

#define VPROC_A_MV_MAX		1150	/* A53/CCI ceiling */
#define VPROC_B_MV_MAX		1100	/* A72 first-version ceiling */
#define BIG_MHZ_MAX		1781	/* A72 first-version ceiling */

/* A53 SRAM LDO (CPULDO) in infracfg_ao; vendor set_cur_volt_sram_l() */
#define CPULDO_CTRL_0		0xF98
#define CPULDO_CTRL_1		0xF9C
#define CPULDO_CTRL_2		0xFA0
#define VSRAM_MV_MIN		1000
#define VSRAM_MV_MAX		1200
#define VSRAM_DIFF_MV		100

#define BITBANG_SCL		151
#define BITBANG_SDA		152
/* Vendor da9214_gpio_default: GPIO61 is an output held low. */
#define DA9214_GPIO_EN		61

/*
 * init-probe.c used a busy loop of 600 iterations (~1.5-2 us/half bit) and
 * worked at first stage.  The kernel module originally used udelay(1),
 * which is marginal on this board's I2C pull-ups.  5 us/half bit is a
 * safe ~100 kHz and the DA9214 has no minimum clock requirement.
 */
#define BB_DELAY_US		5
#define BB_RETRIES		4
#define BB_RECOVER_CLOCKS	9

/* MediaTek ATF IDVFS SMCs (vendor mt_idvfs.h) */
#define MTK_SIP_IDVFS_READ		0xC200035FULL
#define MTK_SIP_IDVFS_SET_FREQ		0xC20003B8ULL
#define MTK_SIP_IDVFS_SET_FREQ_32	0x820003B8ULL
#define MTK_SIP_IDVFS_READ_32		0x8200035FULL
#define MTK_SIP_IDVFS_WRITE		0xC200035EULL
#define MTK_SIP_IDVFS_WRITE_32		0x8200035EULL
#define MTK_SIP_IDVFS_SRAM_SET		0xC20003BFULL
#define MTK_SIP_IDVFS_SRAM_SET_32	0x820003BFULL
#define MTK_SIP_IDVFS_SRAM_GET		0xC20003C0ULL
#define MTK_SIP_IDVFS_SRAM_GET_32	0x820003C0ULL
#define BIG_ARMPLL_CON0_ADDR		0x102224A0
#define BIG_ARMPLL_CON1_ADDR		0x102224A4
/*
 * A72 SRAM LDO code lives in MCUCFG, inside the big cluster power domain,
 * so it can only be touched through the ATF IDVFS calls.  The dedicated
 * 0xC20003C0 query is unimplemented on this firmware (returns -1); the
 * vendor's BigiDVFSSRAMLDOGet() and the mainline mt6797-cpu-sram-regulator
 * driver both read this register through the READ SMC instead.
 */
#define BIG_SRAMLDO_ADDR		0x102222B0
#define BIG_SRAMLDO_CODE_MIN		3	/* 900 mV */
#define BIG_SRAMLDO_CODE_MAX		15	/* 1200 mV */

#define PLL_SETTLE_US		20
#define MUX_SETTLE_US		5
#define PMIC_SETTLE_MS		15

enum { CL_LL = 0, CL_L = 1, CL_B = 2, CL_NR };

enum vproc_backend {
	VP_NONE = 0,
	VP_I2C,
	VP_GPIO,
};

struct nikel_opp {
	const char *name;
	int cluster;
	u32 khz;
	u32 pos_div;
	u32 clk_div;
	u32 vendor_mv;		/* vendor FY VPROC table */
	u32 set_mv;		/* 0 = do not touch the rail (down-clock) */
	bool boot_opp;		/* matches the boot/live clock */
	bool up_only;		/* requires allow_big (A72) */
};

/*
 * Vendor FY tables (mt_cpufreq.c).  LL: 1391..221, L: 1846..325,
 * B: FY0119/FY1221 2314..338.  Only the low-risk middle is exposed.
 * A53 targets keep the existing posdiv/CKDIV fields; A72 targets go
 * through the ATF SMC instead of a CON1 write.
 */
static const struct nikel_opp nikel_opps[] = {
	/* A53 little (LL) */
	{ "ll806",  CL_LL,  806000, 2, 1,  970,    0, true,  false },
	{ "ll897",  CL_LL,  897000, 2, 1, 1000,    0, true,  false },
	{ "ll949",  CL_LL,  949000, 2, 1, 1020, 1020, false, false },
	{ "ll1092", CL_LL, 1092000, 1, 1, 1070, 1070, false, false },
	{ "ll1118", CL_LL, 1118000, 1, 1, 1090, 1090, false, false },
	{ "ll1222", CL_LL, 1222000, 1, 1, 1130, 1130, false, false },
	/* A53 big (L) */
	{ "l1092",  CL_L,  1092000, 1, 1,  970,    0, false, false },
	{ "l1274",  CL_L,  1274000, 1, 1, 1020,    0, true,  false },
	{ "l1417",  CL_L,  1417000, 1, 1, 1070, 1070, false, false },
	{ "l1495",  CL_L,  1495000, 1, 1, 1090, 1090, false, false },
	{ "l1625",  CL_L,  1625000, 1, 1, 1130, 1130, false, false },
	/* A72 big (B), secure big PLL via SMC, vendor divider /1 OPPs */
	{ "b1404",  CL_B,  1404000, 0, 1, 1000,    0, false, true },
	{ "b1495",  CL_B,  1495000, 0, 1, 1000, 1050, false, true },
	{ "b1599",  CL_B,  1599000, 0, 1, 1050, 1050, false, true },
	{ "b1690",  CL_B,  1690000, 0, 1, 1070, 1070, false, true },
	{ "b1781",  CL_B,  1781000, 0, 1, 1070, 1070, false, true },
};

struct da9214_probe_result {
	const char *path;
	u8 reg;
	int ret;
	u8 val;
	bool ok;		/* ret==0 and the value passes the validation */
};

#define PROBE_MAX 64
static struct da9214_probe_result probe_results[PROBE_MAX];
static int probe_count;

static struct kobject *nikel_kobj;
static struct mutex nikel_lock;
static struct mutex bb_lock;

static void __iomem *top_base;
static void __iomem *arm_base;
static void __iomem *apmixed_base;
static void __iomem *gpio_base;
static void __iomem *infracfg_base;
static struct i2c_adapter *vproc_adap;

static enum vproc_backend vproc_backend;
static bool vproc_ok;
static bool vproc_b_ok;
static int vproc_a_mv = -1;
static int vproc_b_mv = -1;

static bool big_ok;
static u32 big_orig_mhz;

static char mode_name[16] = "readonly";
static bool allow_apply;
static bool allow_big;
static bool applied;
static int applied_cluster = -1;
static u32 saved_con1[CL_NR];
static u32 saved_ckdiv;
static u32 saved_muxsel;
static u32 saved_misc;
static u32 saved_b_mhz;

/* ------------------------------------------------------------------ */
/* register helpers                                                    */

static inline u32 rd32(void __iomem *base, u32 off)
{
	return readl(base + off);
}

static inline void wr32(void __iomem *base, u32 off, u32 val)
{
	writel(val, base + off);
}

static u32 mux_shift(int cluster)
{
	switch (cluster) {
	case CL_LL:
		return 2;
	case CL_L:
		return 4;
	case CL_B:
		return 0;
	default:
		return 6;	/* CCI */
	}
}

static u32 ckdiv_field(int cluster)
{
	u32 v = rd32(arm_base, ARMPLLDIV_CKDIV);

	return (cluster == CL_LL) ? ((v >> 5) & 0x1f) : ((v >> 10) & 0x1f);
}

/*
 * Vendor _cpu_freq_calc(): CON1[20:0] is DDS, CON1[26:24] is the POSDIV
 * shift (0=/1, 1=/2, 2=/4), CKDIV is an additional divider.
 */
static u32 freq_calc(u32 con1, u32 ckdiv)
{
	u32 freq = ((con1 & 0x1fffff) * 26) >> 14;
	u32 posdiv = (con1 >> 24) & 0x7;

	switch (posdiv) {
	case 1:
		freq /= 2;
		break;
	case 2:
		freq /= 4;
		break;
	default:
		break;
	}

	switch (ckdiv) {
	case 9:
		freq = freq * 3 / 4;
		break;
	case 10:
		freq = freq * 2 / 4;
		break;
	case 11:
		freq = freq * 1 / 4;
		break;
	case 17:
		freq = freq * 4 / 5;
		break;
	case 18:
		freq = freq * 3 / 5;
		break;
	case 19:
		freq = freq * 2 / 5;
		break;
	case 20:
		freq = freq * 1 / 5;
		break;
	default:
		break;	/* 0 and 8 are /1 */
	}

	return freq * 1000;
}

static u32 opp_dds(const struct nikel_opp *o)
{
	u64 vco_mhz = (u64)(o->khz / 1000) * o->pos_div * o->clk_div;

	return (u32)((vco_mhz << 14) / 26);
}

static u32 opp_posdiv_shift(const struct nikel_opp *o)
{
	return (o->pos_div == 1) ? 0 : (o->pos_div == 2) ? 1 :
	       (o->pos_div == 4) ? 2 : 0;
}

static u32 opp_con1(const struct nikel_opp *o, u32 base)
{
	u32 dds = opp_dds(o);
	u32 shift = opp_posdiv_shift(o);

	return (base & ~(0x7u << 24) & ~0x1fffffu) |
	       (shift << 24) | dds;
}

static bool mainpll_ok(u32 *rate_mhz)
{
	u32 con0 = rd32(apmixed_base, MAINPLL_CON0);
	u32 con1 = rd32(apmixed_base, MAINPLL_CON1);
	u32 pwr = rd32(apmixed_base, MAINPLL_PWR);
	u32 pcw = con1 & 0x1fffff;
	u32 rate;

	/* en_mask = 0xF0000100, PLL_AO; power reg bit31 + bit0 */
	if ((con0 & 0xf0000100) != 0xf0000100)
		return false;
	if ((pwr & 0x80000001) != 0x80000001)
		return false;

	/* pcwbits=21, INTEGER_BITS=7 -> /2^14; postdiv is 0 -> /1 */
	rate = (u32)(((u64)26 * pcw) >> 14);
	*rate_mhz = rate;

	return rate >= 400 && rate <= 1600;
}

static u32 vsel_from_mv(u32 mv)
{
	if (mv < DA9214_VSEL_MIN_MV)
		mv = DA9214_VSEL_MIN_MV;
	if (mv > 1570)
		mv = 1570;
	/* vendor rounds the vsel up, never down */
	return (mv - DA9214_VSEL_MIN_MV + 9) / DA9214_VSEL_STEP_MV;
}

static int mv_from_vsel(u8 vsel)
{
	return DA9214_VSEL_MIN_MV + (vsel & 0x7f) * DA9214_VSEL_STEP_MV;
}

/* ------------------------------------------------------------------ */
/* MediaTek ATF IDVFS SMC (A72 big PLL)                                */

static u64 idvfs_smc(u64 id, u64 a0, u64 a1, u64 a2)
{
	struct arm_smccc_res res;

	arm_smccc_smc(id, a0, a1, a2, 0, 0, 0, 0, &res);
	return res.a0;
}

static int big_read_reg(u32 addr, u32 *val)
{
	u64 v;

	v = idvfs_smc(MTK_SIP_IDVFS_READ, addr, 0, 0);
	if (!v)
		v = idvfs_smc(MTK_SIP_IDVFS_READ_32, addr, 0, 0);

	*val = (u32)v;
	return 0;
}

static int big_write_reg(u32 addr, u32 val)
{
	u64 rc;

	rc = idvfs_smc(MTK_SIP_IDVFS_WRITE, addr, val, 0);
	if (rc)
		rc = idvfs_smc(MTK_SIP_IDVFS_WRITE_32, addr, val, 0);

	return rc ? -EIO : 0;
}

/*
 * Vendor BigiDVFSPOSDIVSet(): CON0[14:12] is log2(divider).  The module
 * always programs divider /1 before SETFREQ.  That makes the SETFREQ
 * argument unambiguous (output == VCO == parameter) and keeps the VCO
 * below 3 GHz for every exposed OPP.
 */
static int big_set_posdiv(u32 field)
{
	u32 con0, v;
	int ret;

	if (field > 2)
		return -ERANGE;

	ret = big_read_reg(BIG_ARMPLL_CON0_ADDR, &con0);
	if (ret || !con0)
		return -ENODEV;

	v = con0 & ~0x1u;			/* disable while changing */
	ret = big_write_reg(BIG_ARMPLL_CON0_ADDR, v);
	if (ret)
		return ret;
	udelay(1);

	v = (v & ~(0x7u << 12)) | ((field & 0x7) << 12);
	ret = big_write_reg(BIG_ARMPLL_CON0_ADDR, v);
	if (ret)
		return ret;
	udelay(1);

	ret = big_write_reg(BIG_ARMPLL_CON0_ADDR, v | 0x1u);
	if (ret)
		return ret;
	udelay(1);

	ret = big_read_reg(BIG_ARMPLL_CON0_ADDR, &con0);
	if (ret)
		return ret;
	if (!(con0 & 0x1) || (((con0 >> 12) & 0x7) != field)) {
		pr_err("nikel-cpufreq: big posdiv readback %#x (want field %u)\n",
		       con0, field);
		return -EIO;
	}

	return 0;
}

static int big_set_mhz(u32 mhz)
{
	u64 rc;

	if (mhz < 200 || mhz > 3000)
		return -ERANGE;

	rc = idvfs_smc(MTK_SIP_IDVFS_SET_FREQ, mhz, 0, 0);
	if (rc)
		rc = idvfs_smc(MTK_SIP_IDVFS_SET_FREQ_32, mhz, 0, 0);

	return rc ? -EIO : 0;
}

/*
 * Vendor BigiDVFSPllGetFreq(): VCO = PCW * 26 / 2^24, output = VCO / posdiv,
 * posdiv = 1 << CON0[14:12].
 */
static int big_get_mhz(u32 *mhz)
{
	u32 con0 = 0, con1 = 0, vco, div;

	big_read_reg(BIG_ARMPLL_CON0_ADDR, &con0);
	big_read_reg(BIG_ARMPLL_CON1_ADDR, &con1);

	if (!con0 || !con1)
		return -ENODEV;

	div = 1u << ((con0 >> 12) & 0x7);
	vco = (u32)(((u64)(con1 & 0x7fffffff) * 26) >> 24);
	*mhz = vco / div;

	if (*mhz < 100 || *mhz > 3000)
		return -ERANGE;

	return 0;
}

/* ------------------------------------------------------------------ */
/* DA9214 raw i2c (may return zeros on this board)                     */

static int da9214_i2c_read(u8 reg, u8 *val)
{
	u8 r = reg;
	struct i2c_msg msgs[2] = {
		{ .addr = DA9214_ADDR, .flags = 0, .len = 1, .buf = &r },
		{ .addr = DA9214_ADDR, .flags = I2C_M_RD, .len = 1, .buf = val },
	};
	int ret;

	if (!vproc_adap)
		return -ENODEV;

	ret = i2c_transfer(vproc_adap, msgs, ARRAY_SIZE(msgs));
	return (ret == 2) ? 0 : ret;
}

static int da9214_i2c_write(u8 reg, u8 val)
{
	u8 buf[2] = { reg, val };
	struct i2c_msg msg = { .addr = DA9214_ADDR, .flags = 0, .len = 2,
			       .buf = buf };
	int ret;

	if (!vproc_adap)
		return -ENODEV;

	ret = i2c_transfer(vproc_adap, &msg, 1);
	return (ret == 1) ? 0 : ret;
}

/* ------------------------------------------------------------------ */
/* DA9214 GPIO bit-bang                                               */
/*
 * Register layout is identical to pinctrl-mt6797.c:
 *   MODE 0x300 + 0x10*(pin/8), DIR 0x000, DOUT 0x100, DIN 0x200.
 * This is the only runtime-testable backend on this board: the mainline
 * i2c controller at 400 kHz push-pull returns zeros, while the vendor
 * programs this chip for 3.4 MHz HS.
 *
 * Differences from the first-stage init-probe.c sequence:
 *  - a 5 us half-bit instead of ~1.5 us (marginal pull-ups),
 *  - a 50 us settle after muxing the pads away from the i2c block,
 *  - nine-clock bus recovery before the first transaction and after a NAK,
 *  - up to BB_RETRIES attempts per transfer,
 *  - GPIO61 forced output-low, matching da9214_gpio_default.
 */

static inline u32 bb_mode_off(unsigned int pin)
{
	return 0x300 + 0x10 * (pin / 8);
}

static inline u32 bb_gpio_off(unsigned int pin, u32 base)
{
	return base + 0x10 * (pin / 32);
}

static void bb_mode(unsigned int pin, unsigned int mode)
{
	u32 off = bb_mode_off(pin);
	u32 sh = (pin % 8) * 4;
	u32 v = rd32(gpio_base, off);

	v = (v & ~(0xfu << sh)) | ((mode & 0xf) << sh);
	wr32(gpio_base, off, v);
}

static void bb_dir(unsigned int pin, int out)
{
	u32 off = bb_gpio_off(pin, 0x000);
	u32 bit = BIT(pin % 32);
	u32 v = rd32(gpio_base, off);

	if (out)
		v |= bit;
	else
		v &= ~bit;
	wr32(gpio_base, off, v);
}

static void bb_set(unsigned int pin, int val)
{
	u32 off = bb_gpio_off(pin, 0x100);
	u32 bit = BIT(pin % 32);
	u32 v = rd32(gpio_base, off);

	if (val)
		v |= bit;
	else
		v &= ~bit;
	wr32(gpio_base, off, v);
}

static int bb_get(unsigned int pin)
{
	u32 off = bb_gpio_off(pin, 0x200);

	return !!(rd32(gpio_base, off) & BIT(pin % 32));
}

static void bb_delay(void)
{
	udelay(BB_DELAY_US);
}

static void bb_scl(int v)
{
	bb_set(BITBANG_SCL, v);
	bb_delay();
}

static void bb_sda(int v)
{
	bb_set(BITBANG_SDA, v);
	bb_delay();
}

static void bb_sda_release(void)
{
	bb_dir(BITBANG_SDA, 0);
	bb_delay();
}

static void bb_sda_drive(void)
{
	bb_dir(BITBANG_SDA, 1);
	bb_delay();
}

static void bb_start(void)
{
	bb_sda_drive();
	bb_sda(1);
	bb_scl(1);
	bb_sda(0);
	bb_scl(0);
}

static void bb_stop(void)
{
	bb_sda_drive();
	bb_sda(0);
	bb_scl(1);
	bb_sda(1);
}

static int bb_write_byte(u8 b)
{
	int i, ack;

	bb_sda_drive();
	for (i = 7; i >= 0; i--) {
		bb_sda((b >> i) & 1);
		bb_scl(1);
		bb_scl(0);
	}
	bb_sda_release();
	bb_scl(1);
	ack = bb_get(BITBANG_SDA);
	bb_scl(0);
	bb_sda_drive();

	return ack;	/* 0 = ACK */
}

static u8 bb_read_byte(int nack)
{
	u32 v = 0;
	int i;

	bb_sda_release();
	for (i = 0; i < 8; i++) {
		bb_scl(1);
		v = (v << 1) | bb_get(BITBANG_SDA);
		bb_scl(0);
	}
	bb_sda_drive();
	bb_sda(nack ? 1 : 0);
	bb_scl(1);
	bb_scl(0);
	bb_sda(1);

	return (u8)v;
}

static u32 bb_saved_mode_scl;
static u32 bb_saved_mode_sda;

static void bb_bus_recover(void)
{
	int i;

	/* Let a slave that is holding SDA low finish, then emit a STOP. */
	bb_sda_release();
	bb_scl(1);
	for (i = 0; i < BB_RECOVER_CLOCKS; i++) {
		bb_scl(0);
		bb_scl(1);
	}
	bb_sda_drive();
	bb_sda(0);
	bb_scl(1);
	bb_sda(1);
}

/* Vendor da9214_gpio_default: GPIO61 output-low, bias disabled. */
static void bb_gpio61_low(void)
{
	bb_mode(DA9214_GPIO_EN, 0);
	bb_dir(DA9214_GPIO_EN, 1);
	bb_set(DA9214_GPIO_EN, 0);
	udelay(10);
}

static bool bb_begin(void)
{
	if (!gpio_base)
		return false;

	mutex_lock(&bb_lock);

	bb_saved_mode_scl = rd32(gpio_base, bb_mode_off(BITBANG_SCL));
	bb_saved_mode_sda = rd32(gpio_base, bb_mode_off(BITBANG_SDA));

	/*
	 * Take the two pads away from the i2c controller and let any
	 * in-flight controller state drain before driving SCL/SDA.
	 */
	bb_mode(BITBANG_SCL, 0);
	bb_mode(BITBANG_SDA, 0);
	bb_dir(BITBANG_SCL, 1);
	bb_dir(BITBANG_SDA, 1);
	bb_set(BITBANG_SCL, 1);
	bb_set(BITBANG_SDA, 1);
	udelay(50);

	bb_gpio61_low();

	return true;
}

static void bb_end(void)
{
	if (!gpio_base)
		return;

	/* Leave the pads idle-high, then hand them back to the i2c block. */
	bb_dir(BITBANG_SCL, 1);
	bb_dir(BITBANG_SDA, 1);
	bb_set(BITBANG_SCL, 1);
	bb_set(BITBANG_SDA, 1);
	wr32(gpio_base, bb_mode_off(BITBANG_SCL), bb_saved_mode_scl);
	wr32(gpio_base, bb_mode_off(BITBANG_SDA), bb_saved_mode_sda);
	bb_delay();

	mutex_unlock(&bb_lock);
}

static int bb_read_once(u8 reg, u8 *val, const char **stage)
{
	int rc;

	*stage = "start";
	bb_start();

	*stage = "write-addr";
	rc = bb_write_byte(DA9214_WRITE_ADDR);
	if (rc)
		goto out;
	*stage = "write-reg";
	rc = bb_write_byte(reg);
	if (rc)
		goto out;

	*stage = "repeated-start";
	bb_start();
	*stage = "read-addr";
	rc = bb_write_byte(DA9214_READ_ADDR);
	if (rc)
		goto out;

	*stage = "read-data";
	*val = bb_read_byte(1);
out:
	bb_stop();
	return rc ? -EIO : 0;
}

static int bb_write_once(u8 reg, u8 val, const char **stage)
{
	int rc;

	*stage = "start";
	bb_start();
	*stage = "write-addr";
	rc = bb_write_byte(DA9214_WRITE_ADDR);
	if (rc)
		goto out;
	*stage = "write-reg";
	rc = bb_write_byte(reg);
	if (rc)
		goto out;
	*stage = "write-data";
	rc = bb_write_byte(val);
out:
	bb_stop();
	return rc ? -EIO : 0;
}

static int da9214_bb_read(u8 reg, u8 *val)
{
	const char *stage = "init";
	int i, rc = -EIO;

	if (!bb_begin())
		return -ENODEV;

	bb_bus_recover();
	for (i = 0; i < BB_RETRIES; i++) {
		rc = bb_read_once(reg, val, &stage);
		if (!rc)
			break;
		bb_bus_recover();
		udelay(100);
	}
	bb_end();

	if (rc) {
		pr_warn_ratelimited("nikel-cpufreq: gpio read 0x%02x failed at %s (%d tries)\n",
				    reg, stage, i + 1);
	} else if (i) {
		pr_info_ratelimited("nikel-cpufreq: gpio read 0x%02x recovered after %d retries\n",
				    reg, i);
	}

	return rc;
}

static int da9214_bb_write(u8 reg, u8 val)
{
	const char *stage = "init";
	int i, rc = -EIO;

	if (!bb_begin())
		return -ENODEV;

	bb_bus_recover();
	for (i = 0; i < BB_RETRIES; i++) {
		rc = bb_write_once(reg, val, &stage);
		if (!rc)
			break;
		bb_bus_recover();
		udelay(100);
	}
	bb_end();

	if (rc)
		pr_warn_ratelimited("nikel-cpufreq: gpio write 0x%02x failed at %s (%d tries)\n",
				    reg, stage, i + 1);

	return rc;
}

/* ------------------------------------------------------------------ */
/* DA9214 backend selection                                            */

static int da9214_read_backend(enum vproc_backend be, u8 reg, u8 *val)
{
	switch (be) {
	case VP_I2C:
		return da9214_i2c_read(reg, val);
	case VP_GPIO:
		return da9214_bb_read(reg, val);
	default:
		return -ENODEV;
	}
}

static int da9214_write_backend(enum vproc_backend be, u8 reg, u8 val)
{
	switch (be) {
	case VP_I2C:
		return da9214_i2c_write(reg, val);
	case VP_GPIO:
		return da9214_bb_write(reg, val);
	default:
		return -ENODEV;
	}
}

static int vproc_read_reg(u8 reg, u8 *val)
{
	return da9214_read_backend(vproc_backend, reg, val);
}

static int vproc_write_reg(u8 reg, u8 val)
{
	return da9214_write_backend(vproc_backend, reg, val);
}

static void probe_add(const char *path, u8 reg, int ret, u8 val, bool ok)
{
	if (probe_count >= PROBE_MAX)
		return;
	probe_results[probe_count].path = path;
	probe_results[probe_count].reg = reg;
	probe_results[probe_count].ret = ret;
	probe_results[probe_count].val = val;
	probe_results[probe_count].ok = ok;
	probe_count++;
}

static bool vsel_plausible(u8 reg, u8 v)
{
	int mv = mv_from_vsel(v);

	if (reg == DA9214_REG_BUCKB) {
		/* 0x30..0x60 = 780..1260 mV; the A72 rail must be on. */
		return v >= 0x30 && v <= 0x60;
	}

	return mv >= 700 && mv <= 1400;
}

/*
 * A single bit-bang read is not enough evidence: the reported failure was
 * one NAK followed by a transfer that "succeeded" with 0x0f (450 mV).
 * Accept BUCKA/BUCKB only when at least two of three reads return the same
 * plausible value.
 */
static int read_buck_verified(enum vproc_backend be, const char *path, u8 reg,
			      u8 *out)
{
	u8 v[3] = { 0, 0, 0 };
	bool ok[3] = { false, false, false };
	int i, j;

	for (i = 0; i < 3; i++) {
		int ret = da9214_read_backend(be, reg, &v[i]);

		ok[i] = !ret && vsel_plausible(reg, v[i]);
		probe_add(path, reg, ret, v[i], ok[i]);
	}

	for (i = 0; i < 3; i++) {
		for (j = i + 1; j < 3; j++) {
			if (ok[i] && ok[j] && v[i] == v[j]) {
				*out = v[i];
				return 0;
			}
		}
	}

	return -EIO;
}

static bool probe_buck(enum vproc_backend be, const char *path,
		       u8 *buck_a, u8 *buck_b, bool *a_ok, bool *b_ok)
{
	*a_ok = !read_buck_verified(be, path, DA9214_REG_BUCKA, buck_a);
	*b_ok = !read_buck_verified(be, path, DA9214_REG_BUCKB, buck_b);

	return *a_ok || *b_ok;
}

static void da9214_probe(void)
{
	const char *path;
	u8 page = 0, status_a = 0, status_b = 0;
	u8 cont_a = 0, cont_b = 0;
	u8 buck_a = 0, buck_b = 0, scan_a = 0, scan_b = 0;
	bool a_ok = false, b_ok = false;
	int rp, rsa, rsb, rca, rcb, rba, rbb;

	probe_count = 0;
	vproc_backend = VP_NONE;
	vproc_ok = false;
	vproc_b_ok = false;
	vproc_a_mv = -1;
	vproc_b_mv = -1;

	/*
	 * The bit-bang is the only proven path on this board, so try it
	 * first and do not disturb the controller/i2c state before it.  The
	 * controller is still probed for the record and used only if the
	 * pads are unavailable or a future DT fix (3.4 MHz HS) makes it
	 * work.  Its 400 kHz push-pull reads return 0x00, which decodes to
	 * 300 mV and is rejected.
	 */
	if (gpio_base) {
		if (probe_buck(VP_GPIO, "gpio", &buck_a, &buck_b,
			       &a_ok, &b_ok))
			vproc_backend = VP_GPIO;
	}

	if (vproc_backend == VP_NONE && vproc_adap) {
		if (probe_buck(VP_I2C, "i2c", &buck_a, &buck_b,
			       &a_ok, &b_ok))
			vproc_backend = VP_I2C;
	}

	if (vproc_backend == VP_NONE)
		return;

	path = (vproc_backend == VP_I2C) ? "i2c" : "gpio";

	if (a_ok) {
		vproc_a_mv = mv_from_vsel(buck_a);
		vproc_ok = true;
	}
	if (b_ok) {
		vproc_b_mv = mv_from_vsel(buck_b);
		vproc_b_ok = true;
	}

	rp = vproc_read_reg(DA9214_REG_PAGE, &page);
	rsa = vproc_read_reg(DA9214_REG_STATUS_A, &status_a);
	rsb = vproc_read_reg(DA9214_REG_STATUS_B, &status_b);
	rca = vproc_read_reg(DA9214_REG_BUCKA_CONT, &cont_a);
	rcb = vproc_read_reg(DA9214_REG_BUCKB_CONT, &cont_b);

	probe_add(path, DA9214_REG_PAGE, rp, page, !rp);
	probe_add(path, DA9214_REG_STATUS_A, rsa, status_a, !rsa);
	probe_add(path, DA9214_REG_STATUS_B, rsb, status_b, !rsb);
	probe_add(path, DA9214_REG_BUCKA_CONT, rca, cont_a, !rca);
	probe_add(path, DA9214_REG_BUCKB_CONT, rcb, cont_b, !rcb);

	/*
	 * Re-read both rails through the selected backend.  Only a
	 * successful, plausible read is allowed to set the cached mV
	 * values; a failed scan read must not erase a verified value.
	 */
	rba = vproc_read_reg(DA9214_REG_BUCKA, &scan_a);
	probe_add(path, DA9214_REG_BUCKA, rba, scan_a,
		  !rba && vsel_plausible(DA9214_REG_BUCKA, scan_a));
	if (!rba && vsel_plausible(DA9214_REG_BUCKA, scan_a)) {
		vproc_a_mv = mv_from_vsel(scan_a);
		vproc_ok = true;
	}

	rbb = vproc_read_reg(DA9214_REG_BUCKB, &scan_b);
	probe_add(path, DA9214_REG_BUCKB, rbb, scan_b,
		  !rbb && vsel_plausible(DA9214_REG_BUCKB, scan_b));
	if (!rbb && vsel_plausible(DA9214_REG_BUCKB, scan_b)) {
		vproc_b_mv = mv_from_vsel(scan_b);
		vproc_b_ok = true;
	}

	if (!vproc_ok && !vproc_b_ok) {
		pr_warn("nikel-cpufreq: %s probe produced no plausible rail; backend disabled\n",
			path);
		vproc_backend = VP_NONE;
	}
}

static int vproc_enable_b(void)
{
	u8 v = 0;
	int ret;

	ret = vproc_read_reg(DA9214_REG_BUCKB_CONT, &v);
	if (ret)
		return ret;
	if (v & 0x1)
		return 0;

	ret = vproc_write_reg(DA9214_REG_BUCKB_CONT, 0x01);
	if (ret)
		return ret;

	udelay(100);
	ret = vproc_read_reg(DA9214_REG_BUCKB_CONT, &v);
	if (ret)
		return ret;
	if (!(v & 0x1)) {
		pr_err("nikel-cpufreq: BUCKB enable did not stick (0x%02x)\n", v);
		return -EIO;
	}

	return 0;
}

static int vproc_set_mv(bool buck_b, u32 mv)
{
	u8 reg = buck_b ? DA9214_REG_BUCKB : DA9214_REG_BUCKA;
	u8 vsel, rb = 0;
	int actual;

	if (buck_b ? !vproc_b_ok : !vproc_ok)
		return -ENODEV;

	vsel = vsel_from_mv(mv);

	if (buck_b) {
		if (!vproc_b_ok)
			return -ENODEV;
		if (vproc_enable_b())
			return -EIO;
	}

	if (vproc_write_reg(reg, vsel))
		return -EIO;

	msleep(2);
	if (vproc_read_reg(reg, &rb))
		return -EIO;

	actual = mv_from_vsel(rb);
	if (actual > (int)mv + 20 || actual < (int)mv - 20) {
		pr_err("nikel-cpufreq: VPROC%c set %u mV readback %d mV\n",
		       buck_b ? 'B' : 'A', mv, actual);
		return -EIO;
	}

	if (buck_b)
		vproc_b_mv = actual;
	else
		vproc_a_mv = actual;

	pr_info("nikel-cpufreq: VPROC%c -> %d mV (vsel 0x%02x)\n",
		buck_b ? 'B' : 'A', actual, vsel);

	return 0;
}

/* ------------------------------------------------------------------ */
/* A53 SRAM LDO (CPULDO)                                               */

/* Vendor encoding: rdata 0/1/2 are 1050/600/700 mV, else 900+(n-3)*25. */
static int ldo_val_to_mv(u32 v)
{
	switch (v) {
	case 0:
		return 1050;
	case 1:
		return 600;
	case 2:
		return 700;
	default:
		return 900 + (int)(v - 3) * 25;
	}
}

static u32 ldo_mv_to_val(u32 mv)
{
	/* round up to the 25 mV step, then vendor VOLT_TO_PMIC_VAL */
	mv = (mv + 24) / 25 * 25;
	if (mv < 900)
		mv = 900;
	return ((mv * 100 - 90000 + 2499) / 2500) + 3;
}

static int vsram_l_get(void)
{
	u32 ctrl0, ctrl1, ctrl2, v1, v2;

	if (!infracfg_base)
		return -ENODEV;

	ctrl0 = rd32(infracfg_base, CPULDO_CTRL_0);
	ctrl1 = rd32(infracfg_base, CPULDO_CTRL_1);
	ctrl2 = rd32(infracfg_base, CPULDO_CTRL_2);
	v1 = ctrl1 & 0xf;
	v2 = ctrl2 & 0xf;

	if ((ctrl0 & 0xff) != 0xff || v1 != v2)
		return -EIO;

	return ldo_val_to_mv(v1);
}

static int vsram_l_set(u32 mv)
{
	u32 val, wdata, i, ctrl0;

	if (!infracfg_base)
		return -ENODEV;

	if (mv < VSRAM_MV_MIN)
		mv = VSRAM_MV_MIN;
	if (mv > VSRAM_MV_MAX)
		mv = VSRAM_MV_MAX;

	val = ldo_mv_to_val(mv);
	wdata = 0;
	for (i = 0; i < 4; i++)
		wdata |= val << (i * 8);

	ctrl0 = rd32(infracfg_base, CPULDO_CTRL_0);
	wr32(infracfg_base, CPULDO_CTRL_0, ctrl0 | 0xff);
	wr32(infracfg_base, CPULDO_CTRL_1, wdata);
	wr32(infracfg_base, CPULDO_CTRL_2, wdata);
	udelay(20);

	return 0;
}

/*
 * Big-cluster SRAM LDO, only reachable through ATF.  The ATF ABI takes
 * mV*100 (vendor mt_idvfs.h: SEC_BIGIDVFSSRAMLDOSET(mv_x100) and
 * mt_cpufreq.c set_cur_volt_sram_b(volt) where volt is mv*100).  The
 * first version passed plain mV, which is 100x too small.
 */
static int big_vsram_set(u32 mv)
{
	u64 rc;

	if (mv < 500 || mv > 1200)
		return -ERANGE;

	rc = idvfs_smc(MTK_SIP_IDVFS_SRAM_SET, mv * 100, 0, 0);
	if (rc)
		rc = idvfs_smc(MTK_SIP_IDVFS_SRAM_SET_32, mv * 100, 0, 0);

	return rc ? -EIO : 0;
}

/*
 * Readback: 0xC20003C0 (BIGIDVFSSRAMLDOGET) is not implemented by this
 * ATF and returns -1.  Dividing that by 100 produced the bogus
 * "42949672 mV".  The vendor's BigiDVFSSRAMLDOGet() and the mainline
 * mt6797-cpu-sram-regulator driver do not use that call at all; they
 * decode MCUCFG 0x102222b0[3:0] through the IDVFS READ SMC.  Use that as
 * the primary path and keep 0xC20003C0 only as a fallback for firmware
 * that does implement it.
 */
static int big_vsram_code_to_mv(u32 code)
{
	if (code < BIG_SRAMLDO_CODE_MIN || code > BIG_SRAMLDO_CODE_MAX)
		return -ERANGE;

	return 900 + (int)(code - BIG_SRAMLDO_CODE_MIN) * 25;
}

static int big_vsram_get(u32 *mv)
{
	u32 ctrl = 0;
	u64 v;

	big_read_reg(BIG_SRAMLDO_ADDR, &ctrl);
	if (ctrl != 0xffffffffu) {
		int decoded = big_vsram_code_to_mv(ctrl & 0xf);

		if (decoded > 0) {
			*mv = (u32)decoded;
			return 0;
		}
	}

	/* Fallback for an ATF that really implements the dedicated query. */
	v = idvfs_smc(MTK_SIP_IDVFS_SRAM_GET, 0, 0, 0);
	if (v == ~0ULL || (u32)v == 0xffffffffu)
		v = idvfs_smc(MTK_SIP_IDVFS_SRAM_GET_32, 0, 0, 0);
	if (v == ~0ULL || (u32)v == 0xffffffffu)
		return -ENODATA;
	if (!v)
		return -EIO;
	/* ABI is mV*100; reject implausible values before dividing. */
	if (v < 50000 || v > 130000)
		return -ERANGE;

	*mv = (u32)v / 100;
	return 0;
}

/* ------------------------------------------------------------------ */
/* PLL                                                                 */

static void misc_set_div(u32 div)
{
	u32 misc = rd32(top_base, CLK_MISC_CFG_0);

	misc = (misc & ~(0x3u << 4)) | ((div & 0x3) << 4);
	wr32(top_base, CLK_MISC_CFG_0, misc);
}

static void mux_set(int cluster, u32 sel)
{
	u32 shift = mux_shift(cluster);
	u32 mux = rd32(arm_base, ARMPLLDIV_MUXSEL);

	mux = (mux & ~(0x3u << shift)) | ((sel & 0x3) << shift);
	wr32(arm_base, ARMPLLDIV_MUXSEL, mux);
}

static void cpu_mux_switch(int cluster, u32 sel, u32 misc_div)
{
	misc_set_div(misc_div);
	mux_set(cluster, sel);
}

static int pll_program(int cluster, u32 con1)
{
	unsigned long flags;
	u32 shift = mux_shift(cluster);
	u32 mux = 0, misc, orig_div;
	const char *why = NULL;
	bool abort = false;

	local_irq_save(flags);

	misc = rd32(top_base, CLK_MISC_CFG_0);
	orig_div = (misc >> 4) & 0x3;

	/* vendor order: CLK_MISC_CFG_0 divider first, then the CPU mux */
	misc_set_div(3 /* /8 */);
	udelay(MUX_SETTLE_US);

	misc = rd32(top_base, CLK_MISC_CFG_0);
	if (((misc >> 4) & 0x3) != 3) {
		why = "clock divider write failed";
		abort = true;
		goto out_armpll;
	}

	mux_set(cluster, 2 /* MAINPLL */);
	udelay(MUX_SETTLE_US);

	mux = rd32(arm_base, ARMPLLDIV_MUXSEL);
	if (((mux >> shift) & 0x3) != 2) {
		why = "MAINPLL mux did not take";
		abort = true;
		goto out_armpll;
	}

	wr32(arm_base, (cluster == CL_LL) ? ARMCAXPLL0_CON1 : ARMCAXPLL1_CON1,
	     con1 | BIT(31));
	udelay(PLL_SETTLE_US);

out_armpll:
	cpu_mux_switch(cluster, 1 /* ARMPLL */, orig_div);
	udelay(MUX_SETTLE_US);

	local_irq_restore(flags);

	if (abort) {
		pr_err("nikel-cpufreq: %s (mux=%#x misc=%#x), no PLL write\n",
		       why, mux, misc);
		return -EIO;
	}

	mux = rd32(arm_base, ARMPLLDIV_MUXSEL);
	if (((mux >> shift) & 0x3) != 1)
		return -EIO;

	return 0;
}

/*
 * A72 big PLL: the vendor sequence switches the B mux to MAINPLL (global
 * /8), calls the ATF set-frequency SMC, then switches back to ARMPLL.
 */
static int big_pll_program(u32 mhz)
{
	unsigned long flags;
	u32 mux = 0, misc, orig_div;
	u32 orig_con0 = 0, orig_posdiv = 0;
	const char *why = NULL;
	bool abort = false, posdiv_dirty = false;
	int ret = 0;

	if (mhz < 200 || mhz > 3000)
		return -ERANGE;

	if (big_read_reg(BIG_ARMPLL_CON0_ADDR, &orig_con0) || !orig_con0)
		return -ENODEV;
	orig_posdiv = (orig_con0 >> 12) & 0x7;

	local_irq_save(flags);

	misc = rd32(top_base, CLK_MISC_CFG_0);
	orig_div = (misc >> 4) & 0x3;

	misc_set_div(3 /* /8 */);
	udelay(MUX_SETTLE_US);

	misc = rd32(top_base, CLK_MISC_CFG_0);
	if (((misc >> 4) & 0x3) != 3) {
		why = "clock divider write failed";
		abort = true;
		goto out;
	}

	mux_set(CL_B, 2 /* MAINPLL */);
	udelay(MUX_SETTLE_US);

	mux = rd32(arm_base, ARMPLLDIV_MUXSEL);
	if (((mux >> mux_shift(CL_B)) & 0x3) != 2) {
		why = "B MAINPLL mux did not take";
		abort = true;
		goto out;
	}

	/*
	 * Program divider /1 first: then SETFREQ's argument is the output
	 * frequency whether ATF interprets it as VCO or as output.
	 */
	ret = big_set_posdiv(0);
	if (!ret) {
		ret = big_set_mhz(mhz);
		if (ret && big_set_posdiv(orig_posdiv))
			posdiv_dirty = true;
	} else {
		/* best effort: put the original CON0 (enable + posdiv) back */
		if (big_write_reg(BIG_ARMPLL_CON0_ADDR, orig_con0))
			posdiv_dirty = true;
	}
	udelay(PLL_SETTLE_US);

out:
	if (posdiv_dirty) {
		/*
		 * The big PLL is in an unknown state.  Keep the B cluster on
		 * the safe /8 MAINPLL instead of exposing a wrong ARMPLL.
		 */
		misc_set_div(3);
		mux_set(CL_B, 2 /* MAINPLL */);
		pr_err("nikel-cpufreq: B left on MAINPLL/8 after PLL failure\n");
	} else {
		cpu_mux_switch(CL_B, 1 /* ARMPLL */, orig_div);
	}
	udelay(MUX_SETTLE_US);
	local_irq_restore(flags);

	if (abort) {
		pr_err("nikel-cpufreq: %s (mux=%#x misc=%#x), no SMC write\n",
		       why, mux, misc);
		return -EIO;
	}
	if (ret) {
		pr_err("nikel-cpufreq: ATF big-PLL set %u MHz failed (%d)\n",
		       mhz, ret);
		return ret;
	}

	mux = rd32(arm_base, ARMPLLDIV_MUXSEL);
	if (((mux >> mux_shift(CL_B)) & 0x3) != 1)
		return -EIO;

	return 0;
}

static int opps_selftest(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(nikel_opps); i++) {
		const struct nikel_opp *o = &nikel_opps[i];
		u32 con1, dec;

		if (o->cluster == CL_B)
			continue;

		con1 = opp_con1(o, (o->cluster == CL_LL) ?
				rd32(arm_base, ARMCAXPLL0_CON1) :
				rd32(arm_base, ARMCAXPLL1_CON1));
		dec = freq_calc(con1, ckdiv_field(o->cluster));

		if (dec != o->khz) {
			pr_err("nikel-cpufreq: selftest %s: con1=%#x dec=%u want=%u\n",
			       o->name, con1, dec, o->khz);
			return -EINVAL;
		}
	}
	return 0;
}

static int big_apply(const struct nikel_opp *o)
{
	u32 mhz = o->khz / 1000;
	u32 want_mv = o->set_mv ? o->set_mv : o->vendor_mv;
	u32 cur_mhz = 0;
	int ret;

	if (!allow_big) {
		pr_warn("nikel-cpufreq: %s needs allow_big=1 (one-shot)\n",
			o->name);
		return -EPERM;
	}
	if (!big_ok) {
		pr_err("nikel-cpufreq: A72 PLL SMC unavailable\n");
		return -ENODEV;
	}
	/*
	 * Vendor BigiDVFSPllSetFreq() refuses when both A72 cores are
	 * offline; the ATF may not have a valid context then.
	 */
	if (!cpu_online(8) && !cpu_online(9)) {
		pr_err("nikel-cpufreq: both A72 cores are offline; refusing\n");
		return -ENODEV;
	}
	if (!vproc_b_ok) {
		pr_err("nikel-cpufreq: BUCKB not readable; refusing A72 up-clock\n");
		return -ENODEV;
	}
	if (mhz > BIG_MHZ_MAX || want_mv > VPROC_B_MV_MAX) {
		pr_err("nikel-cpufreq: %s above the safe cap (%u MHz/%u mV)\n",
		       o->name, BIG_MHZ_MAX, VPROC_B_MV_MAX);
		return -ERANGE;
	}

	if (big_get_mhz(&cur_mhz)) {
		pr_err("nikel-cpufreq: cannot read the A72 PLL; refusing\n");
		return -EIO;
	}
	saved_b_mhz = cur_mhz;

	if (vproc_b_mv < 0) {
		pr_err("nikel-cpufreq: BUCKB voltage unknown; refusing\n");
		return -ENODEV;
	}
	want_mv = max(want_mv, (u32)vproc_b_mv);

	/* Big SRAM LDO first: vendor raises it to 1.2 V before the PLL. */
	ret = big_vsram_set(VSRAM_MV_MAX);
	if (ret) {
		pr_err("nikel-cpufreq: A72 SRAM LDO raise failed, PLL untouched\n");
		return ret;
	}
	udelay(20);
	{
		u32 vsram = 0;
		int vret = big_vsram_get(&vsram);

		if (!vret)
			pr_info("nikel-cpufreq: A72 SRAM LDO readback %u mV\n",
				vsram);
		else if (vret == -ENODATA)
			pr_info("nikel-cpufreq: A72 SRAM LDO readback unavailable (ATF GET unimplemented); rail set to %u mV, actual value unknown\n",
				VSRAM_MV_MAX);
		else
			pr_info("nikel-cpufreq: A72 SRAM LDO readback unavailable (%d); rail set to %u mV, actual value unknown\n",
				vret, VSRAM_MV_MAX);
	}

	if ((int)want_mv > vproc_b_mv) {
		ret = vproc_set_mv(true, want_mv);
		if (ret) {
			pr_err("nikel-cpufreq: BUCKB raise failed, PLL untouched\n");
			return ret;
		}
		msleep(PMIC_SETTLE_MS);
	}

	/* one-shot: a reload is needed for another A72 attempt */
	allow_big = false;

	ret = big_pll_program(mhz);
	if (ret) {
		if (saved_b_mhz)
			big_pll_program(saved_b_mhz);
		return ret;
	}

	udelay(50);
	cur_mhz = 0;
	big_get_mhz(&cur_mhz);
	if (cur_mhz < mhz - 20 || cur_mhz > mhz + 20) {
		pr_err("nikel-cpufreq: B readback %u MHz != %u, restoring\n",
		       cur_mhz, mhz);
		if (saved_b_mhz)
			big_pll_program(saved_b_mhz);
		return -EIO;
	}

	applied = true;
	applied_cluster = CL_B;
	pr_info("nikel-cpufreq: applied %s (A72 %u MHz, BUCKB %d mV)\n",
		o->name, cur_mhz, vproc_b_mv);

	return 0;
}

static int opp_apply(const struct nikel_opp *o)
{
	u32 base, target, ckdiv;
	u32 mainpll_rate = 0;
	int ret;

	if (o->cluster < 0 || o->cluster >= CL_NR)
		return -EINVAL;

	if (o->cluster == CL_B)
		return big_apply(o);

	if (!mainpll_ok(&mainpll_rate)) {
		pr_err("nikel-cpufreq: MAINPLL not usable, refusing to relock\n");
		return -EIO;
	}

	base = rd32(arm_base, (o->cluster == CL_LL) ?
		    ARMCAXPLL0_CON1 : ARMCAXPLL1_CON1);
	target = opp_con1(o, base);

	/* decode check before any write */
	ckdiv = ckdiv_field(o->cluster);
	if (freq_calc(target, ckdiv) != o->khz) {
		pr_err("nikel-cpufreq: %s target decode mismatch\n", o->name);
		return -EINVAL;
	}

	if (freq_calc(base, ckdiv) == o->khz) {
		pr_info("nikel-cpufreq: %s already active, nothing to do\n",
			o->name);
		return 0;
	}

	if (o->set_mv) {
		u32 want_mv;

		if (!vproc_ok || vproc_a_mv < 0) {
			pr_err("nikel-cpufreq: BUCKA not readable; refusing up-clock\n");
			return -ENODEV;
		}
		if (o->set_mv > VPROC_A_MV_MAX) {
			pr_err("nikel-cpufreq: %s above the safe A53 cap\n",
			       o->name);
			return -ERANGE;
		}

		want_mv = max(o->set_mv, (u32)vproc_a_mv);
		if ((int)want_mv > vproc_a_mv) {
			int cur_vsram = vsram_l_get();
			u32 want_vsram;

			/* Vendor invariant: VSRAM >= VPROC, normally VPROC+100. */
			want_vsram = want_mv + VSRAM_DIFF_MV;
			if (want_vsram > VSRAM_MV_MAX)
				want_vsram = VSRAM_MV_MAX;

			/*
			 * The vendor enables the eight LDOs (CTRL_0[7:0])
			 * before touching VPROC.  If the read fails, do the
			 * same and then verify the voltage; do not raise the
			 * core rail with an unknown SRAM setting.
			 */
			if (cur_vsram < 0) {
				pr_warn("nikel-cpufreq: A53 SRAM LDO unreadable; enabling and setting %u mV\n",
					want_vsram);
				ret = vsram_l_set(want_vsram);
				if (ret)
					return ret;
				cur_vsram = vsram_l_get();
				if (cur_vsram < 0) {
					pr_err("nikel-cpufreq: A53 SRAM LDO still unreadable\n");
					return -EIO;
				}
				pr_info("nikel-cpufreq: A53 SRAM -> %d mV\n",
					cur_vsram);
			} else if ((int)want_vsram > cur_vsram) {
				ret = vsram_l_set(want_vsram);
				if (ret)
					return ret;
				cur_vsram = vsram_l_get();
				if (cur_vsram < (int)want_mv) {
					pr_err("nikel-cpufreq: SRAM %d mV < VPROC %u mV\n",
					       cur_vsram, want_mv);
					return -EIO;
				}
				pr_info("nikel-cpufreq: A53 SRAM -> %d mV\n",
					cur_vsram);
			}
			if (cur_vsram < (int)want_mv) {
				pr_err("nikel-cpufreq: SRAM %d mV < VPROC %u mV\n",
				       cur_vsram, want_mv);
				return -EIO;
			}

			ret = vproc_set_mv(false, want_mv);
			if (ret) {
				pr_err("nikel-cpufreq: BUCKA raise failed, PLL untouched\n");
				return ret;
			}
			msleep(PMIC_SETTLE_MS);
		}
	} else {
		pr_info("nikel-cpufreq: %s keeps the current VPROC setpoint\n",
			o->name);
	}

	if (!applied) {
		saved_con1[CL_LL] = rd32(arm_base, ARMCAXPLL0_CON1);
		saved_con1[CL_L] = rd32(arm_base, ARMCAXPLL1_CON1);
		saved_ckdiv = rd32(arm_base, ARMPLLDIV_CKDIV);
		saved_muxsel = rd32(arm_base, ARMPLLDIV_MUXSEL);
		saved_misc = rd32(top_base, CLK_MISC_CFG_0);
	}

	ret = pll_program(o->cluster, target);
	if (ret) {
		pr_err("nikel-cpufreq: %s mux readback failed\n", o->name);
		return ret;
	}

	{
		u32 now = rd32(arm_base, (o->cluster == CL_LL) ?
			       ARMCAXPLL0_CON1 : ARMCAXPLL1_CON1);

		if ((now & ~BIT(31)) != (target & ~BIT(31)) ||
		    freq_calc(now & ~BIT(31), ckdiv) != o->khz) {
			pr_err("nikel-cpufreq: %s readback %#x dec=%u != %u, restoring\n",
			       o->name, now,
			       freq_calc(now & ~BIT(31), ckdiv), o->khz);
			pll_program(o->cluster, base);
			return -EIO;
		}
	}

	applied = true;
	applied_cluster = o->cluster;
	pr_info("nikel-cpufreq: applied %s (%u kHz on %s), MAINPLL=%u MHz\n",
		o->name, o->khz, o->cluster == CL_LL ? "LL" : "L",
		mainpll_rate);

	return 0;
}

static int opp_restore(void)
{
	int ret;

	if (!applied || applied_cluster < 0)
		return 0;

	if (applied_cluster == CL_B) {
		pr_info("nikel-cpufreq: restoring A72 %u MHz (rail left at %d mV)\n",
			saved_b_mhz, vproc_b_mv);
		if (saved_b_mhz && big_pll_program(saved_b_mhz)) {
			pr_err("nikel-cpufreq: A72 restore failed; leaving PLL as-is\n");
			return -EIO;
		}
		applied = false;
		applied_cluster = -1;
		return 0;
	}

	pr_info("nikel-cpufreq: restoring %s CON1=%#x\n",
		applied_cluster == CL_LL ? "LL" : "L",
		saved_con1[applied_cluster]);

	ret = pll_program(applied_cluster, saved_con1[applied_cluster]);
	if (ret) {
		pr_err("nikel-cpufreq: restore relock failed; leaving PLL as-is\n");
		return -EIO;
	}

	/*
	 * CKDIV / MUXSEL / misc divider are already restored by the
	 * sequence; put back the exact saved values defensively.
	 */
	wr32(arm_base, ARMPLLDIV_CKDIV, saved_ckdiv);
	wr32(arm_base, ARMPLLDIV_MUXSEL, saved_muxsel);
	wr32(top_base, CLK_MISC_CFG_0, saved_misc);

	applied = false;
	applied_cluster = -1;
	return 0;
}

/* ------------------------------------------------------------------ */
/* sysfs                                                               */

static const struct nikel_opp *find_opp(const char *name)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(nikel_opps); i++)
		if (sysfs_streq(name, nikel_opps[i].name))
			return &nikel_opps[i];
	return NULL;
}

static const char *cluster_name(int cluster)
{
	switch (cluster) {
	case CL_LL:
		return "ll";
	case CL_L:
		return "l";
	case CL_B:
		return "b";
	default:
		return "?";
	}
}

static ssize_t state_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	u32 ll_con0 = rd32(arm_base, ARMCAXPLL0_CON0);
	u32 ll_con1 = rd32(arm_base, ARMCAXPLL0_CON1);
	u32 ll_con2 = rd32(arm_base, ARMCAXPLL0_CON2);
	u32 l_con0 = rd32(arm_base, ARMCAXPLL1_CON0);
	u32 l_con1 = rd32(arm_base, ARMCAXPLL1_CON1);
	u32 l_con2 = rd32(arm_base, ARMCAXPLL1_CON2);
	u32 cci_con1 = rd32(arm_base, ARMCAXPLL2_CON1);
	u32 mux = rd32(arm_base, ARMPLLDIV_MUXSEL);
	u32 ckdiv = rd32(arm_base, ARMPLLDIV_CKDIV);
	u32 misc = rd32(top_base, CLK_MISC_CFG_0);
	u32 mrate = 0, bmhz = 0;
	bool mok = mainpll_ok(&mrate);
	bool bok = !big_get_mhz(&bmhz);
	int n = 0;

	n += sysfs_emit_at(buf, n, "nikel-cpufreq 0.3\n");
	n += sysfs_emit_at(buf, n, "mode: %s\n", mode_name);
	n += sysfs_emit_at(buf, n, "allow_apply: %d\n", allow_apply);
	n += sysfs_emit_at(buf, n, "allow_big: %d\n", allow_big);
	n += sysfs_emit_at(buf, n, "applied: %s\n",
			applied ? cluster_name(applied_cluster) : "none");
	n += sysfs_emit_at(buf, n, "backend: %s\n",
			vproc_backend == VP_I2C ? "i2c" :
			vproc_backend == VP_GPIO ? "gpio" : "none");
	n += sysfs_emit_at(buf, n, "topckgen: misc_cfg_0=%#010x (muxdiv=%u)\n",
			misc, (misc >> 4) & 0x3);
	n += sysfs_emit_at(buf, n, "armpll: muxsel=%#010x ckdiv=%#010x\n", mux, ckdiv);
	n += sysfs_emit_at(buf, n,
			"ll: con0=%#010x con1=%#010x con2=%#010x freq=%u kHz (posdiv=%u ckdiv=%u)\n",
			ll_con0, ll_con1, ll_con2,
			freq_calc(ll_con1, (ckdiv >> 5) & 0x1f),
			((ll_con1 >> 24) & 0x7) + 1, (ckdiv >> 5) & 0x1f);
	n += sysfs_emit_at(buf, n,
			"l:  con0=%#010x con1=%#010x con2=%#010x freq=%u kHz (posdiv=%u ckdiv=%u)\n",
			l_con0, l_con1, l_con2,
			freq_calc(l_con1, (ckdiv >> 10) & 0x1f),
			((l_con1 >> 24) & 0x7) + 1, (ckdiv >> 10) & 0x1f);
	n += sysfs_emit_at(buf, n, "cci: con1=%#010x (not touched)\n", cci_con1);
	n += sysfs_emit_at(buf, n,
			"b:   %s freq=%u MHz (ATF IDVFS SMC, cap %u MHz)\n",
			bok ? "ok" : "unavailable", bok ? bmhz : 0, BIG_MHZ_MAX);
	n += sysfs_emit_at(buf, n, "mainpll: %s rate=%u MHz\n",
			mok ? "usable" : "NOT usable", mrate);
	n += sysfs_emit_at(buf, n,
			"vproc: A=%d mV B=%d mV a_ok=%d b_ok=%d\n",
			vproc_a_mv, vproc_b_mv, vproc_ok, vproc_b_ok);
	n += sysfs_emit_at(buf, n, "vsram_l: %d mV (CPULDO)\n",
			vsram_l_get());
	{
		u32 vsram_b = 0;
		int vret = big_vsram_get(&vsram_b);

		if (!vret)
			n += sysfs_emit_at(buf, n, "vsram_b: %u mV (MCUCFG)\n",
					vsram_b);
		else
			n += sysfs_emit_at(buf, n,
					"vsram_b: unknown rx %d (MCUCFG/ATF)\n",
					vret);
	}
	n += sysfs_emit_at(buf, n, "fallback: %s\n",
			(vproc_ok || vproc_b_ok) ? "no (rail verifiable)" :
			"yes (up-clocks refused; boot OPPs only)");

	return n;
}

static ssize_t available_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	int n = 0;
	unsigned int i;

	n += sysfs_emit_at(buf, n, "name    cluster khz      vendor_mv set_mv kind\n");
	for (i = 0; i < ARRAY_SIZE(nikel_opps); i++) {
		const struct nikel_opp *o = &nikel_opps[i];

		n += sysfs_emit_at(buf, n, "%-7s %-7s %-8u %-9u %-6u %s\n",
				o->name, cluster_name(o->cluster),
				o->khz, o->vendor_mv, o->set_mv,
				o->boot_opp ? "baseline" :
				(o->set_mv || o->up_only) ? "up" : "down-test");
	}
	return n;
}

static ssize_t plan_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	int n = 0;
	unsigned int i;

	n += sysfs_emit_at(buf, n,
			"name    cluster khz      base_con1   write_con1  decode   mV   vsel\n");
	for (i = 0; i < ARRAY_SIZE(nikel_opps); i++) {
		const struct nikel_opp *o = &nikel_opps[i];
		u32 base, con1, vsel;

		if (o->cluster == CL_B) {
			n += sysfs_emit_at(buf, n,
					"%-7s %-7s %-8u  %-10s  %-10s  %-7s  %u  %u\n",
					o->name, cluster_name(o->cluster), o->khz,
					"SMC", "-", "-", o->set_mv,
					vsel_from_mv(o->set_mv ? o->set_mv :
						     o->vendor_mv));
			continue;
		}

		base = (o->cluster == CL_LL) ?
		       rd32(arm_base, ARMCAXPLL0_CON1) :
		       rd32(arm_base, ARMCAXPLL1_CON1);
		con1 = opp_con1(o, base);
		vsel = vsel_from_mv(o->set_mv ? o->set_mv : o->vendor_mv);

		n += sysfs_emit_at(buf, n,
				"%-7s %-7s %-8u  %#010x  %#010x  %-7u  ",
				o->name, cluster_name(o->cluster),
				o->khz, base, (u32)(con1 | BIT(31)),
				freq_calc(con1, ckdiv_field(o->cluster)));
		if (o->set_mv)
			n += sysfs_emit_at(buf, n, "%u  %u\n", o->set_mv, vsel);
		else
			n += sysfs_emit_at(buf, n, "-  -\n");
	}
	return n;
}

static ssize_t cur_ll_khz_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	return sysfs_emit(buf, "%u\n",
			  freq_calc(rd32(arm_base, ARMCAXPLL0_CON1),
				    (rd32(arm_base, ARMPLLDIV_CKDIV) >> 5) & 0x1f));
}

static ssize_t cur_l_khz_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	return sysfs_emit(buf, "%u\n",
			  freq_calc(rd32(arm_base, ARMCAXPLL1_CON1),
				    (rd32(arm_base, ARMPLLDIV_CKDIV) >> 10) & 0x1f));
}

static ssize_t cur_b_mhz_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	u32 mhz = 0;

	if (big_get_mhz(&mhz))
		return sysfs_emit(buf, "-1\n");
	return sysfs_emit(buf, "%u\n", mhz);
}

static ssize_t mode_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	return sysfs_emit(buf, "%s\n", mode_name);
}

static ssize_t mode_store(struct kobject *k, struct kobj_attribute *a,
			  const char *buf, size_t count)
{
	char name[16];
	const struct nikel_opp *o;
	int ret = 0;

	if (sscanf(buf, "%15s", name) != 1)
		return -EINVAL;

	mutex_lock(&nikel_lock);

	if (sysfs_streq(name, "readonly") || sysfs_streq(name, "off") ||
	    sysfs_streq(name, "restore")) {
		ret = opp_restore();
		if (!ret)
			strscpy(mode_name, "readonly", sizeof(mode_name));
		goto out;
	}

	o = find_opp(name);
	if (!o) {
		ret = -EINVAL;
		goto out;
	}

	if (!allow_apply) {
		pr_warn("nikel-cpufreq: %s refused; write 1 to allow_apply first\n", name);
		ret = -EPERM;
		goto out;
	}

	if (o->cluster == CL_B && !o->up_only) {
		ret = -EINVAL;
		goto out;
	}

	if (applied) {
		ret = opp_restore();
		if (ret)
			goto out;
	}

	ret = opp_apply(o);
	if (ret)
		goto out;

	strscpy(mode_name, o->name, sizeof(mode_name));
out:
	mutex_unlock(&nikel_lock);
	return ret ? ret : count;
}

static ssize_t allow_apply_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	return sysfs_emit(buf, "%d\n", allow_apply);
}

static ssize_t allow_apply_store(struct kobject *k, struct kobj_attribute *a,
			   const char *buf, size_t count)
{
	bool v;
	int ret;

	ret = kstrtobool(buf, &v);
	if (ret)
		return ret;

	mutex_lock(&nikel_lock);
	if (!v) {
		ret = opp_restore();
		if (ret) {
			mutex_unlock(&nikel_lock);
			return ret;
		}
	}
	allow_apply = v;
	mutex_unlock(&nikel_lock);

	pr_info("nikel-cpufreq: allow_apply=%d\n", v);
	return count;
}

static ssize_t allow_big_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	return sysfs_emit(buf, "%d\n", allow_big);
}

static ssize_t allow_big_store(struct kobject *k, struct kobj_attribute *a,
				const char *buf, size_t count)
{
	bool v;
	int ret;

	ret = kstrtobool(buf, &v);
	if (ret)
		return ret;

	mutex_lock(&nikel_lock);
	allow_big = v;
	mutex_unlock(&nikel_lock);

	if (v)
		pr_warn("nikel-cpufreq: allow_big=1: next A72 up-clock is one-shot\n");
	else
		pr_info("nikel-cpufreq: allow_big=0\n");

	return count;
}

static ssize_t restore_store(struct kobject *k, struct kobj_attribute *a,
			     const char *buf, size_t count)
{
	int ret;

	mutex_lock(&nikel_lock);
	ret = opp_restore();
	if (!ret)
		strscpy(mode_name, "readonly", sizeof(mode_name));
	mutex_unlock(&nikel_lock);
	return ret ? ret : count;
}

static ssize_t vproc_probe_show(struct kobject *k, struct kobj_attribute *a,
				char *buf)
{
	int n = 0, i;
	bool data_ok = vproc_ok || vproc_b_ok;

	n += sysfs_emit_at(buf, n, "adapter=2 primary=0x%02x backend=%s\n",
			DA9214_ADDR,
			vproc_backend == VP_I2C ? "i2c" :
			vproc_backend == VP_GPIO ? "gpio" : "none");
	for (i = 0; i < probe_count; i++) {
		n += sysfs_emit_at(buf, n,
				"path=%s reg=0x%02x ret=%d val=0x%02x ok=%d\n",
				probe_results[i].path, probe_results[i].reg,
				probe_results[i].ret, probe_results[i].val,
				probe_results[i].ok);
	}

	if (gpio_base) {
		mutex_lock(&bb_lock);
		n += sysfs_emit_at(buf, n,
				"gpio: 61 mode=0x%x dir=%d out=%d in=%d\n",
				(rd32(gpio_base, bb_mode_off(DA9214_GPIO_EN)) >>
				 ((DA9214_GPIO_EN % 8) * 4)) & 0xf,
				!!(rd32(gpio_base,
					bb_gpio_off(DA9214_GPIO_EN, 0x000)) &
				   BIT(DA9214_GPIO_EN % 32)),
				!!(rd32(gpio_base,
					bb_gpio_off(DA9214_GPIO_EN, 0x100)) &
				   BIT(DA9214_GPIO_EN % 32)),
				bb_get(DA9214_GPIO_EN));
		n += sysfs_emit_at(buf, n,
				"gpio: 151 mode=0x%x dir=%d out=%d in=%d\n",
				(rd32(gpio_base, bb_mode_off(BITBANG_SCL)) >>
				 ((BITBANG_SCL % 8) * 4)) & 0xf,
				!!(rd32(gpio_base,
					bb_gpio_off(BITBANG_SCL, 0x000)) &
				   BIT(BITBANG_SCL % 32)),
				!!(rd32(gpio_base,
					bb_gpio_off(BITBANG_SCL, 0x100)) &
				   BIT(BITBANG_SCL % 32)),
				bb_get(BITBANG_SCL));
		n += sysfs_emit_at(buf, n,
				"gpio: 152 mode=0x%x dir=%d out=%d in=%d\n",
				(rd32(gpio_base, bb_mode_off(BITBANG_SDA)) >>
				 ((BITBANG_SDA % 8) * 4)) & 0xf,
				!!(rd32(gpio_base,
					bb_gpio_off(BITBANG_SDA, 0x000)) &
				   BIT(BITBANG_SDA % 32)),
				!!(rd32(gpio_base,
					bb_gpio_off(BITBANG_SDA, 0x100)) &
				   BIT(BITBANG_SDA % 32)),
				bb_get(BITBANG_SDA));
		mutex_unlock(&bb_lock);
	}

	/*
	 * nonzero=yes used to mean "some transfer returned a byte that was
	 * not 0x00", which accepted 0x0f (450 mV).  It now means the probe
	 * actually validated a plausible BUCKA or BUCKB.
	 */
	n += sysfs_emit_at(buf, n, "a_ok=%d b_ok=%d nonzero=%s\n",
			vproc_ok, vproc_b_ok, data_ok ? "yes" : "no");
	n += sysfs_emit_at(buf, n,
			"conclusion: %s\n",
			data_ok ?
			"DA9214 data plausible (BUCKA/BUCKB verified); voltage is verifiable" :
			"no plausible BUCKA/BUCKB; up-clocks refused (boot OPPs only)");
	return n;
}

static ssize_t vproc_mv_show(struct kobject *k, struct kobj_attribute *a,
			     char *buf)
{
	return sysfs_emit(buf, "%d\n", vproc_a_mv);
}

static ssize_t vproc_b_mv_show(struct kobject *k, struct kobj_attribute *a,
			       char *buf)
{
	return sysfs_emit(buf, "%d\n", vproc_b_mv);
}

static struct kobj_attribute state_attr = __ATTR_RO(state);
static struct kobj_attribute available_attr = __ATTR_RO(available);
static struct kobj_attribute plan_attr = __ATTR_RO(plan);
static struct kobj_attribute cur_ll_attr = __ATTR_RO(cur_ll_khz);
static struct kobj_attribute cur_l_attr = __ATTR_RO(cur_l_khz);
static struct kobj_attribute cur_b_attr = __ATTR_RO(cur_b_mhz);
static struct kobj_attribute mode_attr = __ATTR_RW(mode);
static struct kobj_attribute allow_attr = __ATTR_RW(allow_apply);
static struct kobj_attribute allow_big_attr = __ATTR_RW(allow_big);
static struct kobj_attribute restore_attr = __ATTR_WO(restore);
static struct kobj_attribute probe_attr = __ATTR_RO(vproc_probe);
static struct kobj_attribute vproc_mv_attr = __ATTR_RO(vproc_mv);
static struct kobj_attribute vproc_b_mv_attr = __ATTR_RO(vproc_b_mv);

static struct attribute *nikel_attrs[] = {
	&state_attr.attr,
	&available_attr.attr,
	&plan_attr.attr,
	&cur_ll_attr.attr,
	&cur_l_attr.attr,
	&cur_b_attr.attr,
	&mode_attr.attr,
	&allow_attr.attr,
	&allow_big_attr.attr,
	&restore_attr.attr,
	&probe_attr.attr,
	&vproc_mv_attr.attr,
	&vproc_b_mv_attr.attr,
	NULL,
};

static const struct attribute_group nikel_group = {
	.attrs = nikel_attrs,
};

/* ------------------------------------------------------------------ */
/* init/exit                                                           */

static int __init nikel_cpufreq_init(void)
{
	u32 mhz = 0;
	int ret;

	mutex_init(&nikel_lock);
	mutex_init(&bb_lock);

	top_base = ioremap(TOPCKGEN_PHYS, TOPCKGEN_SIZE);
	arm_base = ioremap(ARMPLL_PHYS, ARMPLL_SIZE);
	apmixed_base = ioremap(APMIXED_PHYS, APMIXED_SIZE);
	gpio_base = ioremap(GPIO_PHYS, GPIO_SIZE);
	infracfg_base = ioremap(INFRACFG_AO_PHYS, INFRACFG_AO_SIZE);
	if (!top_base || !arm_base || !apmixed_base) {
		ret = -ENOMEM;
		goto err_unmap;
	}
	if (!infracfg_base)
		pr_warn("nikel-cpufreq: infracfg_ao map failed; A53 up-clocks off\n");

	vproc_adap = i2c_get_adapter(2);
	if (!vproc_adap)
		pr_warn("nikel-cpufreq: i2c-2 not found; trying bit-bang only\n");

	if (!gpio_base)
		pr_warn("nikel-cpufreq: GPIO map failed; bit-bang unavailable\n");

	big_ok = !big_get_mhz(&mhz);
	if (big_ok) {
		big_orig_mhz = mhz;
		pr_info("nikel-cpufreq: A72 big PLL via ATF = %u MHz\n", mhz);
	} else {
		pr_warn("nikel-cpufreq: A72 big PLL SMC unavailable\n");
	}

	da9214_probe();

	nikel_kobj = kobject_create_and_add("nikel-cpufreq", kernel_kobj);
	if (!nikel_kobj) {
		ret = -ENOMEM;
		goto err_adap;
	}

	ret = sysfs_create_group(nikel_kobj, &nikel_group);
	if (ret) {
		kobject_put(nikel_kobj);
		goto err_adap;
	}

	ret = opps_selftest();
	if (ret)
		pr_err("nikel-cpufreq: OPP selftest failed; apply will be refused\n");

	pr_info("nikel-cpufreq: loaded. LL=%u kHz L=%u kHz A72=%s backend=%s\n",
		freq_calc(rd32(arm_base, ARMCAXPLL0_CON1),
			  (rd32(arm_base, ARMPLLDIV_CKDIV) >> 5) & 0x1f),
		freq_calc(rd32(arm_base, ARMCAXPLL1_CON1),
			  (rd32(arm_base, ARMPLLDIV_CKDIV) >> 10) & 0x1f),
		big_ok ? "smc-ok" : "unavailable",
		vproc_backend == VP_I2C ? "i2c" :
		vproc_backend == VP_GPIO ? "gpio" : "none");

	return 0;

err_adap:
	if (vproc_adap)
		i2c_put_adapter(vproc_adap);
err_unmap:
	if (top_base)
		iounmap(top_base);
	if (arm_base)
		iounmap(arm_base);
	if (apmixed_base)
		iounmap(apmixed_base);
	if (gpio_base)
		iounmap(gpio_base);
	if (infracfg_base)
		iounmap(infracfg_base);
	return ret;
}

static void __exit nikel_cpufreq_exit(void)
{
	mutex_lock(&nikel_lock);
	opp_restore();
	mutex_unlock(&nikel_lock);

	sysfs_remove_group(nikel_kobj, &nikel_group);
	kobject_put(nikel_kobj);

	if (vproc_adap)
		i2c_put_adapter(vproc_adap);
	iounmap(top_base);
	iounmap(arm_base);
	iounmap(apmixed_base);
	if (gpio_base)
		iounmap(gpio_base);
	if (infracfg_base)
		iounmap(infracfg_base);

	pr_info("nikel-cpufreq: unloaded\n");
}

module_init(nikel_cpufreq_init);
module_exit(nikel_cpufreq_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MT6797 nikel fixed-OPP switch (bit-bang DA9214, ATF A72 PLL)");
MODULE_AUTHOR("OpenCode");
