// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal MT6351 USB rail regulators for MT6797.
 *
 * The mainline PMIC wrapper supplies the regmap. Keep this as a separate
 * platform module so it can live in the nikel first-stage ramdisk.
 */

#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/of_regulator.h>

static const unsigned int mt6351_va10_voltages[] = {
	900000, 950000, 1000000, 1050000, 1200000, 1500000, 1800000,
};

static const struct regulator_ops mt6351_fixed_ops = {
	.enable = regulator_enable_regmap,
	.disable = regulator_disable_regmap,
	.is_enabled = regulator_is_enabled_regmap,
};

static const unsigned int mt6351_vcn18_voltages[] = {
	900000, 950000, 1000000, 1050000, 1200000, 1500000, 1800000,
};

static const unsigned int mt6351_vcn28_voltages[] = {
	2800000, 2375000, 2200000, 1800000,
};

static const unsigned int mt6351_vcn33_voltages[] = {
	3300000, 3400000, 3500000, 3600000,
};

static const struct linear_range mt6351_vgpu_ranges[] = {
	REGULATOR_LINEAR_RANGE(600000, 0, 0x7f, 6250),
};

/* VGPU: CON0[1] selects the register VOSEL, CON2[0] is the enable. */
static int mt6351_vgpu_set_voltage_sel(struct regulator_dev *rdev,
				       unsigned int sel)
{
	int ret;

	ret = regmap_update_bits(rdev->regmap, 0x0614, BIT(1), BIT(1));
	if (ret)
		return ret;
	ret = regulator_set_voltage_sel_regmap(rdev, sel);
	if (ret)
		return ret;
	/* VOSEL_ON (CON5) is the active set point when VOSEL_CTRL=1. */
	return regmap_write(rdev->regmap, 0x061e, sel);
}

static int mt6351_vgpu_enable(struct regulator_dev *rdev)
{
	int ret;

	/* CON0[0] EN_CTRL=0 selects software control, CON0[1] selects
	 * the register VOSEL.  The vendor does this before CON2[0]. */
	ret = regmap_update_bits(rdev->regmap, 0x0614, BIT(0) | BIT(1), BIT(1));
	if (ret)
		return ret;
	return regulator_enable_regmap(rdev);
}

static const struct regulator_ops mt6351_vgpu_ops = {
	.enable = mt6351_vgpu_enable,
	.disable = regulator_disable_regmap,
	.is_enabled = regulator_is_enabled_regmap,
	.list_voltage = regulator_list_voltage_linear_range,
	.map_voltage = regulator_map_voltage_linear_range,
	.get_voltage_sel = regulator_get_voltage_sel_regmap,
	.set_voltage_sel = mt6351_vgpu_set_voltage_sel,
};

static const struct regulator_ops mt6351_table_ldo_ops = {
	.enable = regulator_enable_regmap,
	.disable = regulator_disable_regmap,
	.is_enabled = regulator_is_enabled_regmap,
	.list_voltage = regulator_list_voltage_table,
	.map_voltage = regulator_map_voltage_iterate,
	.get_voltage_sel = regulator_get_voltage_sel_regmap,
	.set_voltage_sel = regulator_set_voltage_sel_regmap,
};

static const struct regulator_ops mt6351_va10_ops = {
	.enable = regulator_enable_regmap,
	.disable = regulator_disable_regmap,
	.is_enabled = regulator_is_enabled_regmap,
	.list_voltage = regulator_list_voltage_table,
	.get_voltage_sel = regulator_get_voltage_sel_regmap,
	.set_voltage_sel = regulator_set_voltage_sel_regmap,
};

static const struct regulator_desc mt6351_vusb33_desc = {
	.name = "vusb33",
	.of_match = "vusb33",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_fixed_ops,
	.n_voltages = 1,
	.fixed_uV = 3300000,
	.enable_reg = 0x0a16,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_va10_desc = {
	.name = "va10",
	.of_match = "va10",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_va10_ops,
	.n_voltages = ARRAY_SIZE(mt6351_va10_voltages),
	.volt_table = mt6351_va10_voltages,
	.vsel_reg = 0x0b10,
	.vsel_mask = GENMASK(10, 8),
	.enable_reg = 0x0a6e,
	.enable_mask = BIT(1),
};

/* VLDO28: touch supply (vendor vtouch-supply).  The full MT6351
 * regulator driver is not part of GKI, but the touch only needs this one
 * fixed 2.8V rail, so describe it here next to the USB rails. */
static const struct regulator_desc mt6351_vldo28_desc = {
	.name = "vldo28",
	.of_match = "vldo28",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_fixed_ops,
	.n_voltages = 1,
	.fixed_uV = 2800000,
	/* Vendor field VLDO28_EN_0: CON3 mask 0x1 << shift 1. */
	.enable_reg = 0x0aa2,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vcn18_desc = {
	.name = "vcn18",
	.of_match = "vcn18",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vcn18_voltages),
	.volt_table = mt6351_vcn18_voltages,
	.vsel_reg = 0x0b18,
	.vsel_mask = GENMASK(10, 8),
	.enable_reg = 0x0a52,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vcn28_desc = {
	.name = "vcn28",
	.of_match = "vcn28",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vcn28_voltages),
	.volt_table = mt6351_vcn28_voltages,
	.vsel_reg = 0x0acc,
	.vsel_mask = GENMASK(9, 8),
	.enable_reg = 0x0a0c,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vcn33_bt_desc = {
	.name = "vcn33_bt",
	.of_match = "vcn33-bt",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vcn33_voltages),
	.volt_table = mt6351_vcn33_voltages,
	.vsel_reg = 0x0ada,
	.vsel_mask = GENMASK(10, 9),
	.enable_reg = 0x0a98,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vcn33_wifi_desc = {
	.name = "vcn33_wifi",
	.of_match = "vcn33-wifi",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vcn33_voltages),
	.volt_table = mt6351_vcn33_voltages,
	.vsel_reg = 0x0ada,
	.vsel_mask = GENMASK(10, 9),
	.enable_reg = 0x0a9a,
	.enable_mask = BIT(1),
};

/* SIM supplies: the MT6351 VSIM1/VSIM2 LDOs (vendor pmic.c
 * PMIC_LDO_GEN1(vsim1/vsim2, ...)).  The live DT describes both under
 * pmic/regulators with regulator-always-on, so the core switches them on at
 * registration.  Tables/registers from port/power/mt6351/mt6351-regulator.c. */
static const unsigned int mt6351_vsim_voltages[] = {
	1200000, 1300000, 1700000, 1800000, 1860000, 2760000, 3000000, 3100000,
};

static const struct regulator_desc mt6351_vsim1_desc = {
	.name = "vsim1",
	.of_match = "vsim1",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vsim_voltages),
	.volt_table = mt6351_vsim_voltages,
	.vsel_reg = 0x0aee,
	.vsel_mask = GENMASK(10, 8),
	.enable_reg = 0x0a1c,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vsim2_desc = {
	.name = "vsim2",
	.of_match = "vsim2",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vsim_voltages),
	.volt_table = mt6351_vsim_voltages,
	.vsel_reg = 0x0af2,
	.vsel_mask = GENMASK(10, 8),
	.enable_reg = 0x0a22,
	.enable_mask = BIT(1),
};

/* Camera rails: the sensors take dovdd/avdd/dvdd from the PMIC's own
 * regulator nodes (`pmic/regulators/{vcama,vcamd,vcamio,vgp3}`), which the
 * DT describes but no GKI driver registers.  Tables and registers are the
 * vendor MT6351 ones (port/power/mt6351/mt6351-regulator.c). */
static const unsigned int mt6351_vcama_voltages[] = {
	1500000, 1800000, 2500000, 2800000,
};

static const unsigned int mt6351_vcamd_voltages[] = {
	900000, 950000, 1000000, 1050000, 1100000, 1200000, 1210000,
};

static const unsigned int mt6351_vcamio_voltages[] = {
	900000, 950000, 1000000, 1050000, 1200000, 1500000, 1800000,
};

static const unsigned int mt6351_vgp3_voltages[] = {
	1000000, 1050000, 1100000, 1220000, 1300000, 1500000, 1800000, 1810000,
};

static const struct regulator_desc mt6351_vcama_desc = {
	.name = "vcama",
	.of_match = "vcama",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vcama_voltages),
	.volt_table = mt6351_vcama_voltages,
	.vsel_reg = 0x0ad6,
	.vsel_mask = GENMASK(10, 8),
	.enable_reg = 0x0a12,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vcamd_desc = {
	.name = "vcamd",
	.of_match = "vcamd",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vcamd_voltages),
	.volt_table = mt6351_vcamd_voltages,
	.vsel_reg = 0x0b00,
	.vsel_mask = GENMASK(10, 8),
	.enable_reg = 0x0a40,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vcamio_desc = {
	.name = "vcamio",
	.of_match = "vcamio",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vcamio_voltages),
	.volt_table = mt6351_vcamio_voltages,
	.vsel_reg = 0x0b14,
	.vsel_mask = GENMASK(10, 8),
	.enable_reg = 0x0a58,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vgp3_desc = {
	.name = "vgp3",
	.of_match = "vgp3",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_table_ldo_ops,
	.n_voltages = ARRAY_SIZE(mt6351_vgp3_voltages),
	.volt_table = mt6351_vgp3_voltages,
	.vsel_reg = 0x0afc,
	.vsel_mask = GENMASK(10, 8),
	.enable_reg = 0x0a80,
	.enable_mask = BIT(1),
};

static const struct regulator_desc mt6351_vgpu_desc = {
	.name = "vgpu",
	.of_match = "vgpu",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mt6351_vgpu_ops,
	.n_voltages = 128,
	.linear_ranges = mt6351_vgpu_ranges,
	.n_linear_ranges = ARRAY_SIZE(mt6351_vgpu_ranges),
	.vsel_reg = 0x061c,
	.vsel_mask = GENMASK(6, 0),
	.enable_reg = 0x0618,
	.enable_mask = BIT(0),
};

/*
 * nikel: several board supplies point at the PMIC's own regulator nodes
 * (`pmic/regulators/...`), which no GKI driver claims because the 3.18
 * MT6351 MFD/regulator driver is not part of this kernel.  The kernel then
 * hands consumers -EPROBE_DEFER forever:
 *
 *   consys@18070000  vcn18/vcn28/vcn33-bt/vcn33-wifi  -> no wlan0/hci0
 *   camera@2d/10     vcamio/vcamd/vcama/vgp3         -> s5k3l8/s5k5e8
 *                                                       never probe, so no
 *                                                       camera devices
 *
 * The dedicated /soc/regulator-vcn* nodes are `status = "disabled"` in the
 * live DT, so register these rails here against the PMIC nodes instead:
 * regulator lookup matches on the OF node, so the supply phandles resolve.
 * If a dedicated `mediatek,mt6351-vcn*` node is ever enabled (with the
 * supplies repointed to it), this shim steps aside for that rail.
 */
struct mt6351_board_rail {
	const char *node;
	const char *dedicated_compatible;
	const struct regulator_desc *desc;
};

static const struct mt6351_board_rail mt6351_board_rails[] = {
	{ "vcn18", "mediatek,mt6351-vcn18", &mt6351_vcn18_desc },
	{ "vcn28", "mediatek,mt6351-vcn28", &mt6351_vcn28_desc },
	{ "vcn33-bt", "mediatek,mt6351-vcn33-bt", &mt6351_vcn33_bt_desc },
	{ "vcn33-wifi", "mediatek,mt6351-vcn33-wifi", &mt6351_vcn33_wifi_desc },
	{ "vcama", NULL, &mt6351_vcama_desc },
	{ "vcamd", NULL, &mt6351_vcamd_desc },
	{ "vcamio", NULL, &mt6351_vcamio_desc },
	{ "vgp3", NULL, &mt6351_vgp3_desc },
	{ "vsim1", NULL, &mt6351_vsim1_desc },
	{ "vsim2", NULL, &mt6351_vsim2_desc },
};

static bool mt6351_rail_node_is_driven(const char *compatible)
{
	struct device_node *np = of_find_compatible_node(NULL, NULL, compatible);
	bool driven = np && of_device_is_available(np);

	of_node_put(np);
	return driven;
}

static DEFINE_MUTEX(mt6351_board_rails_lock);
static bool mt6351_board_rails_done;

static void mt6351_register_board_rails(struct device *dev,
					struct regmap *regmap)
{
	struct device_node *pmic, *regulators, *np;
	size_t i;

	mutex_lock(&mt6351_board_rails_lock);
	if (mt6351_board_rails_done) {
		mutex_unlock(&mt6351_board_rails_lock);
		return;
	}
	mt6351_board_rails_done = true;

	pmic = of_get_child_by_name(dev->parent->of_node, "pmic");
	if (!pmic)
		pmic = of_find_compatible_node(NULL, NULL, "mediatek,mt6351");
	if (!pmic) {
		dev_err(dev, "no PMIC node; CONNSYS rails left unregistered\n");
		mutex_unlock(&mt6351_board_rails_lock);
		return;
	}

	regulators = of_get_child_by_name(pmic, "regulators");
	if (!regulators) {
		dev_err(dev, "PMIC has no regulators node; CONNSYS rails left unregistered\n");
		goto out;
	}

	for (i = 0; i < ARRAY_SIZE(mt6351_board_rails); i++) {
		const struct mt6351_board_rail *rail = &mt6351_board_rails[i];
		struct regulator_config config = { };
		struct regulator_init_data *init_data;
		struct regulator_dev *rdev;

		if (rail->dedicated_compatible &&
		    mt6351_rail_node_is_driven(rail->dedicated_compatible)) {
			dev_info(dev, "%s has its own regulator node; not shimming\n",
				 rail->desc->name);
			continue;
		}

		np = of_get_child_by_name(regulators, rail->node);
		if (!np) {
			dev_err(dev, "no %s regulator node; CONNSYS rail missing\n",
				rail->node);
			continue;
		}

		init_data = of_get_regulator_init_data(dev, np, rail->desc);
		if (!init_data) {
			dev_err(dev, "%s: no init data\n", rail->node);
			of_node_put(np);
			continue;
		}

		config.dev = dev;
		config.init_data = init_data;
		config.of_node = np;
		config.regmap = regmap;

		rdev = devm_regulator_register(dev, rail->desc, &config);
		if (IS_ERR(rdev))
			dev_err(dev, "failed to register %s: %ld\n",
				rail->desc->name, PTR_ERR(rdev));
		else
			dev_info(dev, "%s regulator registered (PMIC node)\n",
				 rail->desc->name);
		of_node_put(np);
	}
	of_node_put(regulators);
out:
	of_node_put(pmic);
	mutex_unlock(&mt6351_board_rails_lock);
}

static int mt6351_usb_regulator_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	const struct regulator_desc *desc;
	struct regulator_config config = { };
	struct regulator_init_data *init_data;
	struct regmap *regmap;

	desc = of_device_get_match_data(dev);
	if (!desc)
		return -EINVAL;

	if (!dev->parent)
		return -EPROBE_DEFER;
	regmap = dev_get_regmap(dev->parent, NULL);
	if (!regmap && dev->parent->parent)
		regmap = dev_get_regmap(dev->parent->parent, NULL);
	if (!regmap)
		return -EPROBE_DEFER;

	init_data = of_get_regulator_init_data(dev, dev->of_node, desc);
	if (!init_data)
		return -ENOMEM;

	config.dev = dev;
	config.init_data = init_data;
	config.of_node = dev->of_node;
	config.regmap = regmap;

	if (desc == &mt6351_vgpu_desc) {
		/* 1.0 V: (1000000 - 600000) / 6250 = 64 */
		regmap_update_bits(regmap, 0x0614, BIT(0) | BIT(1), BIT(1));
		regmap_write(regmap, 0x061c, 99);
		regmap_write(regmap, 0x061e, 99);
	}

	{
		struct regulator_dev *rdev;

		rdev = devm_regulator_register(dev, desc, &config);
		if (IS_ERR(rdev))
			return PTR_ERR(rdev);
		dev_info(dev, "%s regulator registered\n", desc->name);
	}

	mt6351_register_board_rails(dev, regmap);

	return 0;
}

static const struct of_device_id mt6351_usb_regulator_of_match[] = {
	{ .compatible = "mediatek,mt6351-vusb33", .data = &mt6351_vusb33_desc },
	{ .compatible = "mediatek,mt6351-va10", .data = &mt6351_va10_desc },
	{ .compatible = "mediatek,mt6351-vldo28", .data = &mt6351_vldo28_desc },
	{ .compatible = "mediatek,mt6351-vcn18", .data = &mt6351_vcn18_desc },
	{ .compatible = "mediatek,mt6351-vcn28", .data = &mt6351_vcn28_desc },
	{ .compatible = "mediatek,mt6351-vcn33-bt", .data = &mt6351_vcn33_bt_desc },
	{ .compatible = "mediatek,mt6351-vcn33-wifi", .data = &mt6351_vcn33_wifi_desc },
	{ .compatible = "mediatek,mt6351-vgpu", .data = &mt6351_vgpu_desc },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6351_usb_regulator_of_match);

static struct platform_driver mt6351_usb_regulator_driver = {
	.probe = mt6351_usb_regulator_probe,
	.driver = {
		.name = "mt6351-usb-regulator",
		.of_match_table = mt6351_usb_regulator_of_match,
	},
};
module_platform_driver(mt6351_usb_regulator_driver);

MODULE_DESCRIPTION("MT6351 USB rail regulators");
MODULE_LICENSE("GPL");
