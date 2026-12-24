// SPDX-License-Identifier: GPL-2.0-only
/*
 * Richtek RT5735 step-down converter
 *
 * This is a mainline-regulator port of the MediaTek vendor driver
 * drivers/misc/mediatek/power/mt6797/rt5735.c (Copyright (C) 2015 Richtek
 * Technology Corp., ChiYuan Huang) as shipped in the nikel 3.18 vendor
 * kernel.  The vendor driver registers itself through MediaTek's private
 * "mtk_gpuregulator_intf" abstraction so that mt_gpufreq.c can drive the
 * GPU rail; that abstraction does not exist in mainline, so this driver
 * exposes the same hardware as an ordinary struct regulator_ops device.
 *
 * Hardware summary (vendor rt5735.h:20-66):
 *
 *   0x03  PID       product id, must read 0x10
 *   0x04  RID       revision id
 *   0x05  FID       function id
 *   0x06  VID       vendor id
 *   0x10  PROGVSEL1 VSEL1: [6:0] voltage code, [7] output enable
 *   0x11  PROGVSEL0 VSEL0: [6:0] voltage code, [7] output enable
 *   0x12  PGOOD     [4] discharge, [1] PGDVS, [0] PGDCDC
 *   0x13  TIME      [4:2] DVS ramp-up slew
 *   0x14  COMMAND   [7] PWM VSEL0, [6] PWM VSEL1, [5] DVS mode
 *   0x16  LIMCONF   [7:6] IOC, [5:4] TPWTH, [2:1] DVS ramp-down slew, [0] rearm
 *
 * The output voltage is selected by the 7-bit code in PROGVSEL:
 *
 *   V = 600000 uV + code * 6250 uV        code 0..127  ->  0.6 .. 1.39375 V
 *
 * (vendor rt5735.c:246-258 set_voltage, :260-273 get_voltage, and the
 * mt_gpufreq.c:838 EXT_RT5735 conversion which uses the identical
 * 6250 uV/step formula.)
 *
 * On the MT6797 boards this chip is the GPU ("VGPU") buck on I2C bus 7 at
 * address 0x1c; mt_gpufreq.c selects it with VGPU_SET_BY_EXTIC and
 * auto-detects it as EXT_RT5735 when the FAN53555 is not populated
 * (mt_gpufreq.c:805-831).
 *
 * Copyright (C) 2015 Richtek Technology Corp.
 * Copyright (C) 2026 The nikel-gki project
 */

#include <linux/bitops.h>
#include <linux/err.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/of_regulator.h>

/* Register map (vendor rt5735.h:20-66). */
#define RT5735_REG_PID			0x03
#define RT5735_REG_RID			0x04
#define RT5735_REG_FID			0x05
#define RT5735_REG_VID			0x06
#define RT5735_REG_PROGVSEL1		0x10
#define RT5735_REG_PROGVSEL0		0x11
#define RT5735_REG_PGOOD		0x12
#define RT5735_REG_TIME			0x13
#define RT5735_REG_COMMAND		0x14
#define RT5735_REG_LIMCONF		0x16

/* PROGVSEL bit fields (vendor rt5735.h:40-42). */
#define RT5735_VSEL_MASK		GENMASK(6, 0)
#define RT5735_VSEL_EN			BIT(7)

/* PGOOD bits (vendor rt5735.h:45-47). */
#define RT5735_DISCHG_MASK		BIT(4)
#define RT5735_PGDVS_MASK		BIT(1)
#define RT5735_PGDCDC_MASK		BIT(0)

/* TIME bits (vendor rt5735.h:50-51). */
#define RT5735_DVSUP_MASK		GENMASK(4, 2)
#define RT5735_DVSUP_SHIFT		2

/* COMMAND bits (vendor rt5735.h:54-56). */
#define RT5735_PWMSEL0_MASK		BIT(7)
#define RT5735_PWMSEL1_MASK		BIT(6)
#define RT5735_DVSMODE_MASK		BIT(5)

/* LIMCONF bits (vendor rt5735.h:59-65). */
#define RT5735_DVSDOWN_MASK		GENMASK(2, 1)
#define RT5735_DVSDOWN_SHIFT		1
#define RT5735_IOC_MASK			GENMASK(7, 6)
#define RT5735_IOC_SHIFT		6
#define RT5735_TPWTH_MASK		GENMASK(5, 4)
#define RT5735_TPWTH_SHIFT		4
#define RT5735_REARM_MASK		BIT(0)

#define RT5735_PRODUCT_ID		0x10

/* V = 600000 + code * 6250, code 0..127 (vendor rt5735.c:246-273). */
#define RT5735_VOLT_MINUV		600000
#define RT5735_VOLT_MAXUV		1393750
#define RT5735_VOLT_STEPUV		6250
#define RT5735_N_VOLTAGES		128

/*
 * Vendor defaults for the four configuration bytes written to
 * PGOOD/TIME/COMMAND at probe (rt5735.c:36-41):
 *
 *   0x12 PGOOD   = 0x00
 *   0x13 TIME    = 0x19
 *   0x14 COMMAND = 0x01
 *   0x16 LIMCONF = 0x63
 *
 * They are then patched from the DT properties in rt5735_parse_platform_data()
 * (rt5735.c:507-528).  Note the vendor writes PGOOD..COMMAND as one 3-byte
 * block and LIMCONF separately because 0x15 is reserved.
 */
#define RT5735_CFG_DEFAULT_PGOOD	0x00
#define RT5735_CFG_DEFAULT_TIME		0x19
#define RT5735_CFG_DEFAULT_COMMAND	0x01
#define RT5735_CFG_DEFAULT_LIMCONF	0x63

/* DT properties (vendor rt5735.c:480-505). */
struct rt5735_pdata {
	bool pgdvs;
	bool pgdcdc;
	bool dvs_mode;
	u32 dvs_up;
	u32 dvs_down;
	u32 ioc;
	u32 tpwth;
	bool rearm;
};

struct rt5735 {
	struct regmap *regmap;
	struct device *dev;
	/*
	 * Which PROGVSEL register is the active set point.  The vendor always
	 * drives VSEL0 (RT_VSEL0 in mt_gpufreq.c:1038/1668/2754), so VSEL0 is
	 * the default; the DT may steer it with "rt,vsel-active" if a board
	 * is wired the other way.
	 */
	unsigned int vsel_reg;
};

static const struct regmap_config rt5735_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = RT5735_REG_LIMCONF,
};

static int rt5735_is_enabled(struct regulator_dev *rdev)
{
	struct rt5735 *priv = rdev_get_drvdata(rdev);
	unsigned int val;
	int ret;

	ret = regmap_read(priv->regmap, priv->vsel_reg, &val);
	if (ret)
		return ret;

	return !!(val & RT5735_VSEL_EN);
}

static int rt5735_enable(struct regulator_dev *rdev)
{
	struct rt5735 *priv = rdev_get_drvdata(rdev);

	return regmap_set_bits(priv->regmap, priv->vsel_reg, RT5735_VSEL_EN);
}

static int rt5735_disable(struct regulator_dev *rdev)
{
	struct rt5735 *priv = rdev_get_drvdata(rdev);

	return regmap_clear_bits(priv->regmap, priv->vsel_reg, RT5735_VSEL_EN);
}

static int rt5735_get_voltage_sel(struct regulator_dev *rdev)
{
	struct rt5735 *priv = rdev_get_drvdata(rdev);
	unsigned int val;
	int ret;

	ret = regmap_read(priv->regmap, priv->vsel_reg, &val);
	if (ret)
		return ret;

	return val & RT5735_VSEL_MASK;
}

static int rt5735_set_voltage_sel(struct regulator_dev *rdev,
				  unsigned int sel)
{
	struct rt5735 *priv = rdev_get_drvdata(rdev);

	/* regmap_update_bits keeps the enable bit [7] intact. */
	return regmap_update_bits(priv->regmap, priv->vsel_reg,
				  RT5735_VSEL_MASK, sel);
}

static const struct regulator_ops rt5735_ops = {
	.enable			= rt5735_enable,
	.disable		= rt5735_disable,
	.is_enabled		= rt5735_is_enabled,
	.get_voltage_sel	= rt5735_get_voltage_sel,
	.set_voltage_sel	= rt5735_set_voltage_sel,
	.list_voltage		= regulator_list_voltage_linear,
};

static const struct regulator_desc rt5735_desc = {
	.name			= "vgpu",
	.of_match		= "vgpu",
	.type			= REGULATOR_VOLTAGE,
	.owner			= THIS_MODULE,
	.ops			= &rt5735_ops,
	.n_voltages		= RT5735_N_VOLTAGES,
	.min_uV			= RT5735_VOLT_MINUV,
	.uV_step		= RT5735_VOLT_STEPUV,
	.vsel_mask		= RT5735_VSEL_MASK,
	.enable_mask		= RT5735_VSEL_EN,
};

/*
 * Vendor conf defaults, patched from DT exactly like
 * rt5735_parse_platform_data() (rt5735.c:507-528).
 */
static void rt5735_apply_pdata(struct rt5735_pdata *pdata, u8 *pgood, u8 *time,
			       u8 *command, u8 *limconf)
{
	if (pdata->pgdvs)
		*pgood |= RT5735_PGDVS_MASK;
	if (pdata->pgdcdc)
		*pgood |= RT5735_PGDCDC_MASK;

	*time &= ~RT5735_DVSUP_MASK;
	*time |= ((pdata->dvs_up << RT5735_DVSUP_SHIFT) & RT5735_DVSUP_MASK);

	if (pdata->dvs_mode)
		*command |= RT5735_DVSMODE_MASK;

	*limconf &= ~RT5735_DVSDOWN_MASK;
	*limconf |= ((pdata->dvs_down << RT5735_DVSDOWN_SHIFT) &
		     RT5735_DVSDOWN_MASK);
	*limconf &= ~RT5735_IOC_MASK;
	*limconf |= ((pdata->ioc << RT5735_IOC_SHIFT) & RT5735_IOC_MASK);
	*limconf &= ~RT5735_TPWTH_MASK;
	*limconf |= ((pdata->tpwth << RT5735_TPWTH_SHIFT) & RT5735_TPWTH_MASK);
	if (pdata->rearm)
		*limconf |= RT5735_REARM_MASK;
}

static int rt5735_parse_dt(struct device *dev, struct rt5735_pdata *pdata)
{
	struct device_node *np = dev->of_node;

	pdata->pgdvs = of_property_read_bool(np, "rt,pgdvs");
	pdata->pgdcdc = of_property_read_bool(np, "rt,pgdcdc");
	pdata->dvs_mode = of_property_read_bool(np, "rt,dvs_mode");
	pdata->rearm = of_property_read_bool(np, "rt,rearm");

	/* Missing properties leave the field 0, as the vendor does. */
	of_property_read_u32(np, "rt,dvs_up", &pdata->dvs_up);
	of_property_read_u32(np, "rt,dvs_down", &pdata->dvs_down);
	of_property_read_u32(np, "rt,ioc", &pdata->ioc);
	of_property_read_u32(np, "rt,tpwth", &pdata->tpwth);

	return 0;
}

/*
 * Vendor rt5735_chip_init() (rt5735.c:530-541): write PGOOD, TIME and
 * COMMAND as one 3-byte block starting at 0x12, then LIMCONF separately.
 */
static int rt5735_chip_init(struct rt5735 *priv, struct rt5735_pdata *pdata)
{
	u8 pgood = RT5735_CFG_DEFAULT_PGOOD;
	u8 time = RT5735_CFG_DEFAULT_TIME;
	u8 command = RT5735_CFG_DEFAULT_COMMAND;
	u8 limconf = RT5735_CFG_DEFAULT_LIMCONF;
	int ret;

	rt5735_apply_pdata(pdata, &pgood, &time, &command, &limconf);

	ret = regmap_write(priv->regmap, RT5735_REG_PGOOD, pgood);
	if (ret)
		return ret;
	ret = regmap_write(priv->regmap, RT5735_REG_TIME, time);
	if (ret)
		return ret;
	ret = regmap_write(priv->regmap, RT5735_REG_COMMAND, command);
	if (ret)
		return ret;

	return regmap_write(priv->regmap, RT5735_REG_LIMCONF, limconf);
}

static int rt5735_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct rt5735 *priv;
	struct rt5735_pdata pdata = { };
	struct regulator_config config = { };
	struct regulator_dev *rdev;
	unsigned int pid = 0, rid = 0, fid = 0, vid = 0;
	int ret;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = dev;
	priv->regmap = devm_regmap_init_i2c(client, &rt5735_regmap_config);
	if (IS_ERR(priv->regmap))
		return dev_err_probe(dev, PTR_ERR(priv->regmap),
				     "failed to initialise regmap\n");

	/*
	 * Chip-ID check, the mainline equivalent of the vendor's
	 * rt_is_hw_exist() (rt5735.c:547-552): a board that does not
	 * populate the chip must not fail the I2C bus, it must simply not
	 * bind.  Returning -ENODEV does exactly that.
	 *
	 * NOTE: the vendor tolerates a failed read here and only rejects a
	 * mismatched id; we require the read to succeed, because on a bus
	 * where nothing ACKs we want a clean "no such device" rather than
	 * a bogus 0x00 id being accepted.
	 */
	ret = regmap_read(priv->regmap, RT5735_REG_PID, &pid);
	if (ret) {
		/*
		 * -ENXIO / -EREMOTEIO from the i2c layer mean "nothing ACKed
		 * at 0x1c", i.e. this board does not populate the RT5735
		 * (the BOE units use the FAN53555 instead).  Report that as a
		 * benign one-liner and do not bind, so the working BOE path is
		 * not disturbed by an error-level message on every boot.
		 */
		if (ret == -ENXIO || ret == -EREMOTEIO)
			dev_info(dev, "no RT5735 at this address, not binding\n");
		else
			dev_warn(dev, "failed to read product id (%d), not binding\n",
				 ret);
		return -ENODEV;
	}
	if (pid != RT5735_PRODUCT_ID) {
		dev_info(dev, "product id 0x%02x is not an RT5735, not binding\n",
			 pid);
		return -ENODEV;
	}

	/*
	 * Diagnostic reads so the tester's dmesg proves which chip was found
	 * even when the regulator itself is not used.
	 */
	if (!regmap_read(priv->regmap, RT5735_REG_RID, &rid) &&
	    !regmap_read(priv->regmap, RT5735_REG_FID, &fid) &&
	    !regmap_read(priv->regmap, RT5735_REG_VID, &vid))
		dev_info(dev, "RT5735 detected: pid=0x%02x rid=0x%02x fid=0x%02x vid=0x%02x\n",
			 pid, rid, fid, vid);
	else
		dev_info(dev, "RT5735 detected: pid=0x%02x\n", pid);

	priv->vsel_reg = RT5735_REG_PROGVSEL0;
	if (of_property_read_bool(dev->of_node, "rt,vsel-active-1"))
		priv->vsel_reg = RT5735_REG_PROGVSEL1;

	rt5735_parse_dt(dev, &pdata);

	ret = rt5735_chip_init(priv, &pdata);
	if (ret)
		return dev_err_probe(dev, ret, "failed to configure chip\n");

	config.dev = dev;
	config.of_node = dev_of_node(dev);
	config.driver_data = priv;
	/*
	 * Honour the DT regulator-name ("vgpu-alt") and the min/max/boot-on
	 * properties.  Without init_data the core would fall back to
	 * desc->name and ignore the DT naming.
	 */
	config.init_data = of_get_regulator_init_data(dev, dev_of_node(dev),
						      &rt5735_desc);

	rdev = devm_regulator_register(dev, &rt5735_desc, &config);
	if (IS_ERR(rdev))
		return dev_err_probe(dev, PTR_ERR(rdev),
				     "failed to register vgpu regulator\n");

	dev_info(dev, "vgpu regulator registered (VSEL%u, %d..%d uV, %duV step)\n",
		 priv->vsel_reg == RT5735_REG_PROGVSEL1 ? 1 : 0,
		 RT5735_VOLT_MINUV, RT5735_VOLT_MAXUV, RT5735_VOLT_STEPUV);

	return 0;
}

static const struct of_device_id rt5735_of_match[] = {
	{ .compatible = "rt,rt5735-regulator" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, rt5735_of_match);

static const struct i2c_device_id rt5735_i2c_id[] = {
	{ "rt5735-regulator", 0 },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(i2c, rt5735_i2c_id);

static struct i2c_driver rt5735_driver = {
	.driver = {
		.name = "rt5735-regulator",
		.of_match_table = rt5735_of_match,
	},
	.probe = rt5735_probe,
	.id_table = rt5735_i2c_id,
};
module_i2c_driver(rt5735_driver);

MODULE_DESCRIPTION("Richtek RT5735 step-down converter regulator");
MODULE_AUTHOR("ChiYuan Huang <cy_huang@richtek.com>");
MODULE_LICENSE("GPL");
