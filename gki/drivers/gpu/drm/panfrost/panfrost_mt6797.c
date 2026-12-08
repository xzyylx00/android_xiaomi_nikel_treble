// SPDX-License-Identifier: GPL-2.0
/*
 * MT6797 power sequence around Panfrost's generic one.
 *
 * The vendor order is GPU LDOs, VGPU, VCG, MFG_ASYNC, MFG, cores, BG3D,
 * 100 us, bus-protection release, async timing.  Panfrost powers the
 * domains first and has no LDO or protection step, so these callbacks
 * supply what comes before and after.
 *
 * Fixed point: VGPU at 1.0 V, the GPU mux on a running clock, no OPP table.
 * The MFGPLL is not touched.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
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

#define MT6797_VGPU_UV			1000000
#define MT6797_VGPU_UV_MAX		1013000
#define MT6797_VGPU_LDO_UV		1218750
#define MT6797_MAX_RATE			520000000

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

static int mt6797_set_clocks(struct device *dev)
{
	struct clk *sel, *parent, *sel_52m, *parent_52m;
	const char *parent_name;
	unsigned long rate;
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
		ret = clk_set_rate(parent, 500500000);
		if (ret)
			return dev_err_probe(dev, ret, "failed to set the mfgpll rate\n");
		ret = clk_prepare_enable(parent);
		if (ret)
			return dev_err_probe(dev, ret, "failed to enable the mfgpll\n");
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

	dev_info(dev, "mt6797: GPU clock %lu Hz, 52M clock %lu Hz\n", rate,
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
	struct reset_control *rstc;
	struct panfrost_mt6797 *mt;
	struct clk *core;
	u32 en;
	int ret;

	mt = devm_kzalloc(dev, sizeof(*mt), GFP_KERNEL);
	if (!mt)
		return -ENOMEM;
	pfdev->platform_data = mt;

	/* Panfrost asks for these after the domains; refuse without them here. */
	core = devm_clk_get(dev, NULL);
	if (IS_ERR(core))
		return PTR_ERR(core);

	mt->vgpu = devm_regulator_get(dev, "mali");
	if (IS_ERR(mt->vgpu))
		return PTR_ERR(mt->vgpu);

	mt->infracfg = syscon_regmap_lookup_by_phandle(np, "mediatek,infracfg");
	if (IS_ERR(mt->infracfg))
		return PTR_ERR(mt->infracfg);

	mt->mfg = syscon_regmap_lookup_by_phandle(np, "mediatek,mfgsys");
	if (IS_ERR(mt->mfg))
		return PTR_ERR(mt->mfg);

	rstc = reset_control_get_exclusive(dev, NULL);
	if (IS_ERR(rstc))
		return PTR_ERR(rstc);

	ret = mt6797_enable_vgpu_ldo(dev, mt);
	if (ret)
		goto err_put_reset;

	ret = regulator_get_voltage(mt->vgpu);
	if (ret < 0) {
		dev_err_probe(dev, ret, "failed to read VGPU voltage\n");
		goto err_put_reset;
	}
	dev_info(dev, "mt6797: VGPU inherited at %d uV\n", ret);

	/* The vendor's 500 MHz point is 1.0006 V; never rely on inheritance. */
	ret = regulator_set_voltage(mt->vgpu, MT6797_VGPU_UV,
				    MT6797_VGPU_UV_MAX);
	if (ret) {
		dev_err_probe(dev, ret, "failed to set VGPU to %d-%d uV\n",
			      MT6797_VGPU_UV, MT6797_VGPU_UV_MAX);
		goto err_put_reset;
	}
	dev_info(dev, "mt6797: VGPU set to %d uV\n",
		 regulator_get_voltage(mt->vgpu));

	mt6797_log_inherited(dev, mt);

	ret = mt6797_set_clocks(dev);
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

	ret = regulator_enable(mt->vgpu);
	if (ret)
		goto err_ldo;

	dev_info(dev, "mt6797: VGPU on at %d uV, enabled=%d\n",
		 regulator_get_voltage(mt->vgpu), regulator_is_enabled(mt->vgpu));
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

	regulator_disable(mt->vgpu);
	regmap_write(mt->infracfg, MT6797_GPULDO_EN, 0);
}

const struct panfrost_platform_ops panfrost_mt6797_ops = {
	.power_early = mt6797_power_early,
	.power_late = mt6797_power_late,
	.unpower_early = mt6797_unpower_early,
	.unpower_late = mt6797_unpower_late,
};
