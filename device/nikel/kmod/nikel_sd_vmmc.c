// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_sd_vmmc - expose the MT6351 VMCH rail as the SD "vmmc" supply.
 *
 * The live msdc1 node has no vmmc-supply property.  regulator_dev_lookup()
 * falls back to a global lookup by name when a DT consumer has no supply
 * phandle, so registering a regulator literally named "vmmc" gives the
 * mainline mtk-sd driver a real supply without touching the DTB:
 *
 *   mmc_regulator_get_supply() -> devm_regulator_get_optional(dev, "vmmc")
 *       -> of_get_regulator() = NULL
 *       -> regulator_lookup_by_name("vmmc") = this regulator
 *
 * It is kept separate from mt6351-usb.ko so reloading it cannot disturb the
 * USB rails (vusb33/va10/vldo28/vgpu) that module owns.
 *
 * VMCH registers (vendor mt6351):
 *   CON0     0x0a2e  bit 1 = enable
 *   ANA_CON0 0x0ace  bit 8 = VSEL (0: 3.0 V, 1: 3.3 V)
 */

#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>

#define MT6351_VMCH_CON0	0x0a2e
#define MT6351_VMCH_EN		BIT(1)
#define MT6351_VMCH_ANA_CON0	0x0ace
#define MT6351_VMCH_VSEL_MASK	BIT(8)

static const unsigned int nk_vmmc_voltages[] = {
	3000000, 3300000,
};

static const struct regulator_ops nk_vmmc_ops = {
	.enable = regulator_enable_regmap,
	.disable = regulator_disable_regmap,
	.is_enabled = regulator_is_enabled_regmap,
	.list_voltage = regulator_list_voltage_table,
	.map_voltage = regulator_map_voltage_iterate,
	.get_voltage_sel = regulator_get_voltage_sel_regmap,
	.set_voltage_sel = regulator_set_voltage_sel_regmap,
};

static const struct regulator_desc nk_vmmc_desc = {
	.name = "vmmc",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &nk_vmmc_ops,
	.n_voltages = ARRAY_SIZE(nk_vmmc_voltages),
	.volt_table = nk_vmmc_voltages,
	.vsel_reg = MT6351_VMCH_ANA_CON0,
	.vsel_mask = MT6351_VMCH_VSEL_MASK,
	.enable_reg = MT6351_VMCH_CON0,
	.enable_mask = MT6351_VMCH_EN,
	.enable_time = 1000,
};

static struct regulator_init_data nk_vmmc_init_data = {
	.constraints = {
		.name = "vmmc",
		.min_uV = 3000000,
		.max_uV = 3300000,
		.valid_ops_mask = REGULATOR_CHANGE_VOLTAGE |
				  REGULATOR_CHANGE_STATUS,
		.always_on = true,
		.boot_on = true,
	},
};

static struct regulator_dev *nk_rdev;
static struct platform_device *nk_pwrap;

static int __init nk_vmmc_init(void)
{
	struct device_node *np;
	struct regulator_config config = { };
	struct regmap *regmap;
	int ret;

	np = of_find_node_by_path("/soc/pwrap@1000d000");
	if (!np)
		np = of_find_node_by_path("/pwrap@1000d000");
	if (!np)
		return -ENODEV;

	nk_pwrap = of_find_device_by_node(np);
	of_node_put(np);
	if (!nk_pwrap)
		return -ENODEV;

	regmap = dev_get_regmap(&nk_pwrap->dev, NULL);
	if (!regmap) {
		put_device(&nk_pwrap->dev);
		nk_pwrap = NULL;
		return -EPROBE_DEFER;
	}

	config.dev = &nk_pwrap->dev;
	config.regmap = regmap;
	config.init_data = &nk_vmmc_init_data;

	nk_rdev = regulator_register(&nk_pwrap->dev, &nk_vmmc_desc, &config);
	if (IS_ERR(nk_rdev)) {
		ret = PTR_ERR(nk_rdev);
		nk_rdev = NULL;
		put_device(&nk_pwrap->dev);
		nk_pwrap = NULL;
		return dev_err_probe(config.dev, ret, "cannot register vmmc\n");
	}

	dev_info(config.dev, "registered vmmc (VMCH, 3.0-3.3 V)\n");
	return 0;
}

static void __exit nk_vmmc_exit(void)
{
	if (nk_rdev)
		regulator_unregister(nk_rdev);
	if (nk_pwrap)
		put_device(&nk_pwrap->dev);
}

module_init(nk_vmmc_init);
module_exit(nk_vmmc_exit);

MODULE_DESCRIPTION("MT6351 VMCH as the nikel SD vmmc supply");
MODULE_LICENSE("GPL");
MODULE_AUTHOR("nikel GKI port");
