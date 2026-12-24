// SPDX-License-Identifier: GPL-2.0
/*
 * MT6797 power sequence around Panfrost's generic one.
 *
 * The vendor order is GPU LDOs, VGPU, VCG, MFG_ASYNC, MFG, cores, BG3D,
 * 100 us, bus-protection release, async timing.  Panfrost powers the
 * domains first and has no LDO or protection step, so these callbacks
 * supply what comes before and after.
 *
 * The GPU runs at one vendor OPP from the type-2 (M-bin) ladder, selected
 * once before the domains come up: the MFGPLL is programmed to the matching
 * rate and the FAN53555 VGPU rail is raised to the vendor voltage first.
 * Runtime DVFS is deliberately not enabled; changing MFGPLL under a live
 * GPU would need the vendor's UNIVPLL bypass and a drain, which the mainline
 * clock/Panfrost path does not implement yet.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/math64.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/reset.h>
#include <linux/soc/mediatek/infracfg.h>

#include "panfrost_device.h"
#include "panfrost_mt6797.h"

#define MT6797_GPULDO_EN		0xfbc
#define MT6797_GPULDO_EN_ALL		0x1ff
#define MT6797_GPULDO_VOSEL_0_3		0xfc0
#define MT6797_GPULDO_VOSEL_4_7		0xfc4
#define MT6797_GPULDO_VOSEL_8		0xfc8
#define MT6797_GPULDO_RSV_H_0_7		0xfd8
#define MT6797_GPULDO_RSV_H_8		0xfe4

#define MT6797_MFG_PROT_MASK		(BIT(21) | BIT(23))
#define MT6797_MFG_PROT_TIMEOUT_US	10000

#define MT6797_MFG_ASYNC_CON		0x1c
#define MT6797_MFG_ASYNC_TIMING_MASK	0xf
#define MT6797_MFG_ASYNC_TIMING		0x5
#define MT6797_MFG_DEBUG_SEL		0x180
#define MT6797_MFG_DEBUG_A		0x184
#define MT6797_MFG_DEBUG_IDLE		BIT(2)
#define MT6797_MFG_IDLE_TIMEOUT_US	100000
#define MT6797_MFG_PMU_START		0x3e0
#define MT6797_MFG_PMU_END		0x3f0

/* MT6351 BUCK_VGPU: CON0/VOSEL_CTRL, CON2 enable, CON5/6 voltage. */
#define MT6797_MT6351_VGPU_CON0		0x0614
#define MT6797_MT6351_VGPU_VSEL		0x061c
#define MT6797_MT6351_VGPU_VSEL_ON	0x061e
#define MT6797_MT6351_VGPU_CON2		0x0618
#define MT6797_MT6351_VGPU_SEL		99	/* 1.21875 V */

#define MT6797_VGPU_LDO_UV		1218750
#define MT6797_MAX_RATE			700000000
#define MT6797_DEFAULT_RATE_KHZ		610000
#define MT6797_VGPU_STEP_UV		12826	/* FAN53555 option-4 VSEL step */

/*
 * APMIXEDSYS MFGPLL_CON1: [26:24] post-divider field (postdiv = 1 << field),
 * [20:0] 21-bit PCW.  The vendor type-2 ladder uses post-div 4 at >=250 MHz
 * and post-div 8 below it.  Bit 31 is the self-clearing PCW change trigger.
 */
#define MT6797_APMIXED_MFGPLL_CON1	0x244
#define MT6797_MFGPLL_PCW_MASK		GENMASK(20, 0)
#define MT6797_MFGPLL_POSTDIV_SHIFT	24
#define MT6797_MFGPLL_POSTDIV_MASK	GENMASK(26, 24)
#define MT6797_MFGPLL_FIN		26000000

static int mt6797_parent = 2;
module_param_named(mt6797_parent, mt6797_parent, int, 0444);
MODULE_PARM_DESC(mt6797_parent, "MT6797 GPU clock: 0 = clk26m, 1 = syspll_d3, 2 = mfgpll (default)");

static int mt6797_stop_after_power = 0;
module_param_named(stop_after_power, mt6797_stop_after_power, int, 0444);
MODULE_PARM_DESC(mt6797_stop_after_power, "Stop after MFG power/BG3D, before GPU register access");

static int mt6797_stop_before_power_late = 0;
module_param_named(stop_before_power_late, mt6797_stop_before_power_late, int, 0444);
MODULE_PARM_DESC(stop_before_power_late, "Stop after genpd MFG, before BG3D/protect/MFGSYS");

static int mt6797_vgpu_ldo = 1;
module_param_named(mt6797_vgpu_ldo, mt6797_vgpu_ldo, int, 0444);
MODULE_PARM_DESC(mt6797_vgpu_ldo, "Enable the MT6351 BUCK_VGPU rail (default 1)");

/*
 * Vendor MT6797 type-2 (M-bin) GPU OPP ladder, mt_gpufreq_opp_tbl_e1_2 in
 * drivers/misc/mediatek/base/power/mt6797/mt_gpufreq.c.  The voltages are the
 * vendor's FAN53555 VSEL values (mV x 100 in that table): 603000 uV plus
 * code * 12826 uV reproduces every point exactly.
 *
 * 500500 is the bring-up frequency rather than a vendor point; it shares the
 * 1.0006 V rail with the vendor 520 MHz entry.
 */
struct mt6797_opp {
	u32 khz;
	u32 uv;
};

static const struct mt6797_opp mt6797_opps[] = {
	{ 700000, 1128900 },	/* vendor idx 0 */
	{ 610000, 1077600 },	/* vendor idx 1 */
	{ 520000, 1000600 },	/* vendor idx 2 */
	{ 500500, 1000600 },	/* mainline bring-up point */
	{ 442500,  975000 },	/* vendor idx 3 */
	{ 365000,  910800 },	/* vendor idx 4 */
	{ 301500,  898000 },	/* vendor idx 5 */
	{ 238000,  859500 },	/* vendor idx 6 */
};

/*
 * Applied when the driver probes/binds, before the MFG domains are powered.
 * 610 MHz is the vendor's "600M" sustainable point; 700 MHz is the vendor
 * maximum for this bin.
 */
static int mt6797_rate_khz = MT6797_DEFAULT_RATE_KHZ;
module_param_named(mt6797_rate_khz, mt6797_rate_khz, int, 0644);
MODULE_PARM_DESC(mt6797_rate_khz,
		 "MT6797 GPU clock in kHz (238000/301500/365000/442500/500500/520000/610000/700000, applied on probe; default 610000)");

static const struct mt6797_opp *mt6797_opp_for_khz(u32 khz)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(mt6797_opps); i++)
		if (mt6797_opps[i].khz == khz)
			return &mt6797_opps[i];

	return NULL;
}

static const struct {
	u32 reg;
	u32 mask;
	u32 val;
} mt6797_ldo_setup[] = {
	{ MT6797_GPULDO_RSV_H_0_7, GENMASK(31, 0), 0x88888888 },
	{ MT6797_GPULDO_RSV_H_8, GENMASK(3, 0), 0x00000008 },
	{ MT6797_GPULDO_VOSEL_0_3, GENMASK(31, 0), 0x0f0f0f0f },
	{ MT6797_GPULDO_VOSEL_4_7, GENMASK(31, 0), 0x0f0f0f0f },
	{ MT6797_GPULDO_VOSEL_8, GENMASK(31, 0), 0x0000000f },
};

struct panfrost_mt6797 {
	struct regulator *vgpu;
	struct regmap *infracfg;
	struct regmap *mfg;
	struct regmap *pwrap;
	void __iomem *apmixed;
	bool core_enabled;
};

/* mt6351-usb owns the pwrap regmap; the VGPU rail lives on that PMIC. */
static struct regmap *mt6797_pwrap_regmap(struct device *dev)
{
	struct device_node *np;
	struct platform_device *pdev;
	struct regmap *regmap;

	np = of_find_compatible_node(NULL, NULL, "mediatek,mt6797-pwrap");
	if (!np)
		return ERR_PTR(-ENODEV);

	pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pdev)
		return ERR_PTR(-ENODEV);

	regmap = dev_get_regmap(&pdev->dev, NULL);
	put_device(&pdev->dev);

	return regmap ? regmap : ERR_PTR(-ENODEV);
}

static int mt6797_enable_vgpu_ldo(struct device *dev, struct panfrost_mt6797 *mt)
{
	u32 con2 = 0, vsel = 0, vsel_on = 0;
	int ret;

	if (!mt6797_vgpu_ldo)
		return 0;

	mt->pwrap = mt6797_pwrap_regmap(dev);
	if (IS_ERR(mt->pwrap)) {
		dev_warn(dev, "mt6797: no pwrap regmap for BUCK_VGPU: %ld\n",
			 PTR_ERR(mt->pwrap));
		mt->pwrap = NULL;
		return 0;
	}

	/* CON0[1] selects VOSEL, CON0[0]=0 keeps it under software control. */
	ret = regmap_update_bits(mt->pwrap, MT6797_MT6351_VGPU_CON0,
				 BIT(0) | BIT(1), BIT(1));
	if (ret)
		return ret;
	ret = regmap_write(mt->pwrap, MT6797_MT6351_VGPU_VSEL,
			   MT6797_MT6351_VGPU_SEL);
	if (ret)
		return ret;
	ret = regmap_write(mt->pwrap, MT6797_MT6351_VGPU_VSEL_ON,
			   MT6797_MT6351_VGPU_SEL);
	if (ret)
		return ret;
	ret = regmap_update_bits(mt->pwrap, MT6797_MT6351_VGPU_CON2,
				 BIT(0), BIT(0));
	if (ret)
		return ret;

	regmap_read(mt->pwrap, MT6797_MT6351_VGPU_CON2, &con2);
	regmap_read(mt->pwrap, MT6797_MT6351_VGPU_VSEL, &vsel);
	regmap_read(mt->pwrap, MT6797_MT6351_VGPU_VSEL_ON, &vsel_on);
	dev_info(dev, "mt6797: BUCK_VGPU con2=%#x vsel=%#x vsel_on=%#x (%d uV)\n",
		 con2, vsel, vsel_on, MT6797_VGPU_LDO_UV);

	if (!(con2 & BIT(0)))
		return dev_err_probe(dev, -EIO, "BUCK_VGPU enable did not stick\n");
	return 0;
}

static void mt6797_iounmap(void *addr)
{
	iounmap(addr);
}

/*
 * Program MFGPLL_CON1 directly, as the vendor mt_gpufreq code does.  The
 * generic mtk_pll set_rate path cannot be used reliably here: "mfg-mfgpll"
 * in the GPU node is the 1:1 mfgpll_ck fixed factor, and a rate request on
 * it does not change the hardware on this PLL.  The mux is parked on
 * syspll_d3 while this runs, so MFGPLL is not feeding the GPU during the
 * change.  Returns the rate the register now describes.
 */
static unsigned long mt6797_mfgpll_program(struct panfrost_mt6797 *mt, u32 khz)
{
	u32 postdiv = khz >= 250000 ? 4 : 8;
	u64 pcw = (u64)khz * 1000 * postdiv << 14;
	u32 val;

	do_div(pcw, MT6797_MFGPLL_FIN);

	val = readl(mt->apmixed + MT6797_APMIXED_MFGPLL_CON1);
	val &= ~(MT6797_MFGPLL_POSTDIV_MASK | MT6797_MFGPLL_PCW_MASK);
	val |= ((ffs(postdiv) - 1) << MT6797_MFGPLL_POSTDIV_SHIFT) | (u32)pcw;
	writel(val, mt->apmixed + MT6797_APMIXED_MFGPLL_CON1);
	writel(val | BIT(31), mt->apmixed + MT6797_APMIXED_MFGPLL_CON1);
	udelay(50);

	val = readl(mt->apmixed + MT6797_APMIXED_MFGPLL_CON1) &
	      MT6797_MFGPLL_PCW_MASK;
	return (unsigned long)div_u64((u64)MT6797_MFGPLL_FIN * val, 1ULL << 14) /
	       postdiv;
}

static int mt6797_set_clocks(struct device *dev, struct panfrost_mt6797 *mt,
			     const struct mt6797_opp *opp)
{
	struct clk *sel, *parent, *sel_52m, *parent_52m, *park;
	const char *parent_name;
	unsigned long actual = 0, rate, want;
	int ret;

	switch (mt6797_parent) {
	case 1:
		parent_name = "mfg-syspll-d3";
		break;
	case 2:
		parent_name = "mfg-mfgpll";
		break;
	default:
		parent_name = "mfg-26m";
		break;
	}

	sel = devm_clk_get(dev, "mfg-sel");
	if (IS_ERR(sel))
		return PTR_ERR(sel);
	parent = devm_clk_get(dev, parent_name);
	if (IS_ERR(parent))
		return PTR_ERR(parent);
	sel_52m = devm_clk_get(dev, "mfg-52m-sel");
	if (IS_ERR(sel_52m))
		return PTR_ERR(sel_52m);
	parent_52m = devm_clk_get(dev, "mfg-52m-parent");
	if (IS_ERR(parent_52m))
		return PTR_ERR(parent_52m);

	ret = clk_set_parent(sel_52m, parent_52m);
	if (ret)
		return dev_err_probe(dev, ret, "failed to set the 52M parent\n");

	if (mt6797_parent == 2) {
		want = (unsigned long)opp->khz * 1000;

		park = devm_clk_get(dev, "mfg-syspll-d3");
		if (IS_ERR(park))
			return PTR_ERR(park);

		/* Park the GPU mux (vendor UNIVPLL bypass) before MFGPLL change. */
		ret = clk_set_parent(sel, park);
		if (ret)
			return dev_err_probe(dev, ret,
					     "failed to park the GPU clock mux\n");

		ret = clk_prepare_enable(parent);
		if (ret)
			return dev_err_probe(dev, ret,
					     "failed to enable the mfgpll\n");

		actual = mt6797_mfgpll_program(mt, opp->khz);
		dev_info(dev, "mt6797: MFGPLL %u kHz -> %lu Hz\n",
			 opp->khz, actual);
		if (actual + 1000000 < want || actual > want + 1000000)
			dev_warn(dev, "mt6797: MFGPLL readback %lu Hz, wanted %lu Hz\n",
				 actual, want);
	}

	ret = clk_set_parent(sel, parent);
	if (ret)
		return dev_err_probe(dev, ret, "failed to set the GPU clock parent\n");

	ret = clk_prepare_enable(sel);
	if (ret)
		return dev_err_probe(dev, ret, "failed to enable the GPU clock mux\n");
	ret = clk_prepare_enable(sel_52m);
	if (ret)
		return dev_err_probe(dev, ret, "failed to enable the 52M clock mux\n");

	rate = clk_get_rate(sel);
	if (!rate || rate > MT6797_MAX_RATE)
		return dev_err_probe(dev, -ERANGE, "GPU clock at %lu Hz\n", rate);
	if (mt6797_parent == 2 && actual > MT6797_MAX_RATE)
		return dev_err_probe(dev, -ERANGE, "MFGPLL at %lu Hz\n", actual);

	dev_info(dev, "mt6797: GPU clock %lu Hz (%u kHz OPP), 52M clock %lu Hz\n",
		 mt6797_parent == 2 ? actual : rate, opp->khz,
		 clk_get_rate(sel_52m));
	return 0;
}

static void mt6797_log_inherited(struct device *dev, struct panfrost_mt6797 *mt)
{
	u32 en = 0, vosel = 0, vosel8 = 0, rsv = 0, rsv8 = 0, prot = 0, sta = 0;

	regmap_read(mt->infracfg, MT6797_GPULDO_EN, &en);
	regmap_read(mt->infracfg, MT6797_GPULDO_VOSEL_0_3, &vosel);
	regmap_read(mt->infracfg, MT6797_GPULDO_VOSEL_8, &vosel8);
	regmap_read(mt->infracfg, MT6797_GPULDO_RSV_H_0_7, &rsv);
	regmap_read(mt->infracfg, MT6797_GPULDO_RSV_H_8, &rsv8);
	regmap_read(mt->infracfg, INFRA_TOPAXI_PROTECTEN, &prot);
	regmap_read(mt->infracfg, INFRA_TOPAXI_PROTECTSTA1, &sta);

	dev_info(dev, "mt6797: inherited LDO en %#x vosel %#x/%#x rsv %#x/%#x, protect %#x/%#x\n",
		 en, vosel, vosel8, rsv, rsv8, prot, sta);
}

static int mt6797_setup_ldos(struct device *dev, struct panfrost_mt6797 *mt)
{
	u32 val;
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(mt6797_ldo_setup); i++) {
		ret = regmap_update_bits(mt->infracfg, mt6797_ldo_setup[i].reg,
					 mt6797_ldo_setup[i].mask, mt6797_ldo_setup[i].val);
		if (ret)
			return ret;

		ret = regmap_read(mt->infracfg, mt6797_ldo_setup[i].reg, &val);
		if (ret)
			return ret;

		if ((val & mt6797_ldo_setup[i].mask) != mt6797_ldo_setup[i].val)
			return dev_err_probe(dev, -EIO, "LDO %#x reads %#x, wrote %#x\n",
					     mt6797_ldo_setup[i].reg, val,
					     mt6797_ldo_setup[i].val);
	}

	return 0;
}

static int mt6797_protect(struct panfrost_mt6797 *mt, bool on)
{
	u32 val;

	regmap_update_bits(mt->infracfg, INFRA_TOPAXI_PROTECTEN, MT6797_MFG_PROT_MASK,
			   on ? MT6797_MFG_PROT_MASK : 0);

	return regmap_read_poll_timeout(mt->infracfg, INFRA_TOPAXI_PROTECTSTA1, val,
					(val & MT6797_MFG_PROT_MASK) ==
					(on ? MT6797_MFG_PROT_MASK : 0),
					10, MT6797_MFG_PROT_TIMEOUT_US);
}

/* Before the domains. Nothing has touched the hardware when this defers. */
static int mt6797_power_early(struct panfrost_device *pfdev)
{
	struct device *dev = pfdev->dev;
	struct device_node *np = dev->of_node;
	struct device_node *ap;
	struct reset_control *rstc;
	struct panfrost_mt6797 *mt;
	struct clk *core;
	const struct mt6797_opp *opp;
	u32 en;
	u32 vsel;
	int ret;

	mt = devm_kzalloc(dev, sizeof(*mt), GFP_KERNEL);
	if (!mt)
		return -ENOMEM;
	pfdev->platform_data = mt;

	/* Panfrost asks for these after the domains; refuse without them here. */
	core = devm_clk_get(dev, NULL);
	if (IS_ERR(core))
		return PTR_ERR(core);

	/*
	 * The GPU rail has two board populations: FAN53555 @0x60 (BOE) and
	 * RT5735 @0x1c (units without the FAN53555).  Both are described in
	 * DT; only one chip is populated.  Try "mali" first so the BOE path
	 * is unchanged, then fall back to "mali-alt".  -ENODEV means the
	 * DT property is absent or the provider never bound; -EPROBE_DEFER
	 * must be propagated (do not swallow it) so the core retries once
	 * the i2c driver has probed.
	 */
	mt->vgpu = devm_regulator_get_optional(dev, "mali");
	if (IS_ERR(mt->vgpu)) {
		int mali_err = PTR_ERR(mt->vgpu);

		mt->vgpu = devm_regulator_get_optional(dev, "mali-alt");
		if (IS_ERR(mt->vgpu)) {
			int alt_err = PTR_ERR(mt->vgpu);

			mt->vgpu = NULL;
			if (mali_err == -EPROBE_DEFER || alt_err == -EPROBE_DEFER) {
				dev_warn(dev,
					 "mt6797: GPU rail providers not ready (mali=%d mali-alt=%d), deferring\n",
					 mali_err, alt_err);
				return -EPROBE_DEFER;
			}
			dev_warn(dev,
				 "mt6797: no usable GPU rail (mali=%d mali-alt=%d); no external buck on this board\n",
				 mali_err, alt_err);
		} else {
			dev_info(dev, "mt6797: using RT5735 \"mali-alt\" GPU rail\n");
		}
	}

	mt->infracfg = syscon_regmap_lookup_by_phandle(np, "mediatek,infracfg");
	if (IS_ERR(mt->infracfg))
		return PTR_ERR(mt->infracfg);

	mt->mfg = syscon_regmap_lookup_by_phandle(np, "mediatek,mfgsys");
	if (IS_ERR(mt->mfg))
		return PTR_ERR(mt->mfg);

	ap = of_find_compatible_node(NULL, NULL, "mediatek,mt6797-apmixedsys");
	if (!ap)
		return dev_err_probe(dev, -ENODEV, "no APMIXEDSYS node\n");
	mt->apmixed = of_iomap(ap, 0);
	of_node_put(ap);
	if (!mt->apmixed)
		return dev_err_probe(dev, -ENOMEM, "failed to map APMIXEDSYS\n");
	ret = devm_add_action_or_reset(dev, mt6797_iounmap, mt->apmixed);
	if (ret)
		return ret;

	rstc = reset_control_get_exclusive(dev, NULL);
	if (IS_ERR(rstc))
		return PTR_ERR(rstc);

	ret = mt6797_enable_vgpu_ldo(dev, mt);
	if (ret)
		goto err_put_reset;

	if (mt->vgpu) {
		ret = regulator_get_voltage(mt->vgpu);
		if (ret < 0) {
			dev_err_probe(dev, ret, "failed to read VGPU voltage\n");
			goto err_put_reset;
		}
		dev_info(dev, "mt6797: VGPU inherited at %d uV\n", ret);
	} else {
		dev_info(dev, "mt6797: using MT6351 BUCK_VGPU for the GPU rail\n");
	}

	opp = mt6797_opp_for_khz((u32)mt6797_rate_khz);
	if (!opp) {
		dev_err_probe(dev, -EINVAL,
			      "unsupported mt6797_rate_khz=%d (238000/301500/365000/442500/500500/520000/610000/700000)\n",
			      mt6797_rate_khz);
		goto err_put_reset;
	}

	/*
	 * Use the vendor voltage for the chosen OPP; a +/- half-step window
	 * makes the linear FAN53555 map land on the nearest VSEL code instead
	 * of rounding every request up one 12.826 mV step.
	 */
	if (mt->vgpu) {
		ret = regulator_set_voltage(mt->vgpu,
					    opp->uv - MT6797_VGPU_STEP_UV / 2,
					    opp->uv + MT6797_VGPU_STEP_UV / 2);
		if (ret) {
			dev_err_probe(dev, ret, "failed to set VGPU for %u kHz (%u uV)\n",
				      opp->khz, opp->uv);
			goto err_put_reset;
		}
		vsel = regulator_get_voltage(mt->vgpu);
		if ((int)vsel < 0) {
			ret = (int)vsel;
			dev_err_probe(dev, ret, "failed to read back VGPU voltage\n");
			goto err_put_reset;
		}
		dev_info(dev, "mt6797: VGPU set to %d uV for %u kHz OPP (%u uV)\n",
			 (int)vsel, opp->khz, opp->uv);
		if (vsel + MT6797_VGPU_STEP_UV < opp->uv ||
		    vsel > opp->uv + MT6797_VGPU_STEP_UV)
			dev_warn(dev, "mt6797: VGPU %u uV is not the %u uV OPP point\n",
				 vsel, opp->uv);
	}

	mt6797_log_inherited(dev, mt);

	ret = mt6797_set_clocks(dev, mt, opp);
	if (ret)
		goto err_put_reset;

	ret = mt6797_setup_ldos(dev, mt);
	if (ret)
		goto err_put_reset;

	/* The vendor's one pulse at init, with the domains still off. */
	reset_control_assert(rstc);
	udelay(1);
	reset_control_deassert(rstc);
	reset_control_put(rstc);

	ret = mt6797_protect(mt, true);
	if (ret)
		return dev_err_probe(dev, ret, "MFG bus protection not acknowledged\n");

	ret = regmap_write(mt->infracfg, MT6797_GPULDO_EN, MT6797_GPULDO_EN_ALL);
	if (ret)
		return ret;

	ret = regmap_read(mt->infracfg, MT6797_GPULDO_EN, &en);
	if (!ret && en != MT6797_GPULDO_EN_ALL)
		ret = dev_err_probe(dev, -EIO, "LDO enable reads %#x\n", en);
	if (ret)
		goto err_ldo;

	if (mt->vgpu) {
		ret = regulator_enable(mt->vgpu);
		if (ret)
			goto err_ldo;
		dev_info(dev, "mt6797: VGPU on at %d uV, enabled=%d\n",
			 regulator_get_voltage(mt->vgpu),
			 regulator_is_enabled(mt->vgpu));
	} else {
		dev_info(dev, "mt6797: MT6351 BUCK_VGPU enabled for GPU\n");
	}
	return 0;

err_ldo:
	regmap_write(mt->infracfg, MT6797_GPULDO_EN, 0);
	return ret;

err_put_reset:
	reset_control_put(rstc);
	return ret;
}

/* After the domains and BG3D, before the first GPU register. */
static int mt6797_power_late(struct panfrost_device *pfdev)
{
	struct panfrost_mt6797 *mt = pfdev->platform_data;
	struct device *dev = pfdev->dev;
	u32 before = 0, after = 0, pmu = 0, off;
	int ret;

	if (mt6797_stop_before_power_late) {
		dev_info(dev, "mt6797: stopping after genpd, before BG3D/protect/MFGSYS\n");
		return -EINVAL;
	}

	ret = clk_prepare_enable(pfdev->clock);
	if (ret)
		return dev_err_probe(dev, ret, "failed to enable BG3D\n");
	mt->core_enabled = true;
	dev_info(dev, "mt6797: BG3D on at %lu Hz\n", clk_get_rate(pfdev->clock));

	udelay(100);

	ret = mt6797_protect(mt, false);
	if (ret)
		return dev_err_probe(dev, ret, "MFG bus protection release not acknowledged\n");

	regmap_read(mt->mfg, MT6797_MFG_ASYNC_CON, &before);
	regmap_update_bits(mt->mfg, MT6797_MFG_ASYNC_CON,
			   MT6797_MFG_ASYNC_TIMING_MASK,
			   MT6797_MFG_ASYNC_TIMING);
	regmap_read(mt->mfg, MT6797_MFG_ASYNC_CON, &after);

	dev_info(dev, "mt6797: MFG_ASYNC_CON %#x -> %#x\n", before, after);

	/* The vendor primes the MFG PMU before touching the GPU registers. */
	for (off = MT6797_MFG_PMU_START; off <= MT6797_MFG_PMU_END; off += 4)
		regmap_write(mt->mfg, off, 0xffffffff);

	regmap_read(mt->mfg, MT6797_MFG_PMU_START, &pmu);
	dev_info(dev, "mt6797: MFG PMU 0x%x = %#x\n", MT6797_MFG_PMU_START, pmu);
	udelay(100);

	/*
	 * LK may leave the GPU reset state/register pipeline inconsistent on
	 * some panel variants.  The vendor re-pulses reset after the power
	 * domains and BG3D clock are live, immediately before the first GPU
	 * register access; doing the same here avoids a first-read wedge on
	 * the NT35596 phantom unit.
	 */
	{
		struct reset_control *rstc =
			reset_control_get_exclusive(dev, NULL);

		if (!IS_ERR(rstc)) {
			reset_control_assert(rstc);
			udelay(10);
			reset_control_deassert(rstc);
			udelay(100);
			reset_control_put(rstc);
			dev_info(dev, "mt6797: GPU reset pulsed after power-up\n");
		} else {
			dev_warn(dev, "mt6797: no GPU reset control for post-power pulse: %ld\n",
				 PTR_ERR(rstc));
		}
	}

	if (mt6797_stop_after_power) {
		dev_info(dev, "mt6797: stopping before GPU registers\n");
		return -EINVAL;
	}

	return 0;
}

/* Before BG3D stops. */
static void mt6797_unpower_early(struct panfrost_device *pfdev)
{
	struct panfrost_mt6797 *mt = pfdev->platform_data;
	struct device *dev = pfdev->dev;
	u32 val;

	/* Only touch MFGSYS while its BG3D clock is on. */
	if (mt->core_enabled) {
		regmap_write(mt->mfg, MT6797_MFG_DEBUG_SEL, 0x3);
		if (regmap_read_poll_timeout(mt->mfg, MT6797_MFG_DEBUG_A, val,
					     val & MT6797_MFG_DEBUG_IDLE, 10,
					     MT6797_MFG_IDLE_TIMEOUT_US))
			dev_warn(dev, "mt6797: MFG not idle before power off: %#x\n", val);
	} else {
		dev_info(dev, "mt6797: BG3D was never enabled, skipping MFGSYS idle wait\n");
	}

	if (mt6797_protect(mt, true))
		dev_warn(dev, "mt6797: MFG bus protection not acknowledged at power off\n");

	if (mt->core_enabled) {
		clk_disable_unprepare(pfdev->clock);
		mt->core_enabled = false;
	}
}

/* After the domains. Vendor order: VGPU off, then the LDOs. */
static void mt6797_unpower_late(struct panfrost_device *pfdev)
{
	struct panfrost_mt6797 *mt = pfdev->platform_data;

	if (mt->vgpu)
		regulator_disable(mt->vgpu);
	regmap_write(mt->infracfg, MT6797_GPULDO_EN, 0);
}

const struct panfrost_platform_ops panfrost_mt6797_ops = {
	.power_early = mt6797_power_early,
	.power_late = mt6797_power_late,
	.unpower_early = mt6797_unpower_early,
	.unpower_late = mt6797_unpower_late,
};
