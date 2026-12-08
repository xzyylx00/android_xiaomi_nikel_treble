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
