// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_vibrator - MT6351 PMIC vibrator for the Redmi Note 4.
 *
 * The vibrator is driven by the PMIC, not a GPIO:
 *   0x0a3a LDO_VIBR_CON0  bit 1 = VIBR_EN
 *   0x0ae6 VIBR_ANA_CON0  bits 8..10 = output voltage select
 * (2.8 V for the DT's vib_vol = 5).
 *
 * Exposes the Android-style /sys/class/timed_output/vibrator/enable
 * interface: writing a duration in milliseconds turns the motor on and a
 * delayed work turns it off (process context: PMIC access can sleep).  The node is a child of the pwrap so the PMIC
 * regmap comes from the parent device.
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/of.h>
#include <linux/workqueue.h>
#include <linux/device.h>

#define MT6351_LDO_VIBR_CON0	0x0a3a
#define MT6351_VIBR_ANA_CON0	0x0ae6
#define VIBR_EN			BIT(1)
#define VIBR_VOSEL_MASK		(0x7 << 8)
#define VIBR_VOSEL_SHIFT	8

#define VIBR_MAX_MS		10000

struct nk_vib {
	struct regmap *regmap;
	struct delayed_work off_work;
	bool on;
};

static void nk_vib_set(struct nk_vib *v, bool on)
{
	if (v->on == on)
		return;
	v->on = on;
	regmap_update_bits(v->regmap, MT6351_LDO_VIBR_CON0, VIBR_EN,
			   on ? VIBR_EN : 0);
}

/* Runs in process context: regmap access can sleep (pwrap mutex/SPI), so
 * it must not be done from the timer softirq (that was the v146 panic). */
static void nk_vib_off_work(struct work_struct *work)
{
	struct nk_vib *v = container_of(to_delayed_work(work),
					struct nk_vib, off_work);

	nk_vib_set(v, false);
}

static ssize_t enable_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct nk_vib *v = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", v->on ? 1 : 0);
}

static ssize_t enable_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct nk_vib *v = dev_get_drvdata(dev);
	unsigned int ms;
	int ret;

	ret = kstrtouint(buf, 10, &ms);
	if (ret)
		return ret;
	if (ms > VIBR_MAX_MS)
		ms = VIBR_MAX_MS;

	if (!ms) {
		cancel_delayed_work_sync(&v->off_work);
		nk_vib_set(v, false);
		return count;
	}

	nk_vib_set(v, true);
	schedule_delayed_work(&v->off_work, msecs_to_jiffies(ms));
	return count;
}

static DEVICE_ATTR(enable, 0644, enable_show, enable_store);

/* sysfs forbids world-writable attributes at build time; chmod the file
 * at runtime so adb shell (uid 2000) can test the motor without adb root. */
static const struct attribute nk_enable_attr = {
	.name = "enable",
	.mode = 0666,
};

static struct class *nk_vib_class;

static int nk_vib_probe(struct platform_device *pdev)
{
	struct nk_vib *v;
	struct device *dev;
	u32 vol = 5;
	int ret;

	v = devm_kzalloc(&pdev->dev, sizeof(*v), GFP_KERNEL);
	if (!v)
		return -ENOMEM;

	if (!pdev->dev.parent)
		return -EPROBE_DEFER;
	v->regmap = dev_get_regmap(pdev->dev.parent, NULL);
	if (!v->regmap)
		return -EPROBE_DEFER;

	of_property_read_u32(pdev->dev.of_node, "vib_vol", &vol);
	vol &= 0x7;
	regmap_update_bits(v->regmap, MT6351_VIBR_ANA_CON0, VIBR_VOSEL_MASK,
			   vol << VIBR_VOSEL_SHIFT);
	regmap_update_bits(v->regmap, MT6351_LDO_VIBR_CON0, VIBR_EN, 0);

	INIT_DELAYED_WORK(&v->off_work, nk_vib_off_work);

	if (!nk_vib_class) {
		nk_vib_class = class_create("timed_output");
		if (IS_ERR(nk_vib_class)) {
			ret = PTR_ERR(nk_vib_class);
			nk_vib_class = NULL;
			return ret;
		}
	}

	dev = device_create(nk_vib_class, &pdev->dev, MKDEV(0, 0), v,
			    "vibrator");
	if (IS_ERR(dev))
		return PTR_ERR(dev);

	ret = device_create_file(dev, &dev_attr_enable);
	if (ret) {
		device_destroy(nk_vib_class, MKDEV(0, 0));
		return ret;
	}
	(void)sysfs_chmod_file(&dev->kobj, &nk_enable_attr, 0666);

	dev_set_drvdata(&pdev->dev, v);
	dev_info(&pdev->dev, "vibrator VOSEL=%u (timed_output/vibrator)\n",
		 vol);
	return 0;
}

static int nk_vib_remove(struct platform_device *pdev)
{
	struct nk_vib *v = dev_get_drvdata(&pdev->dev);

	cancel_delayed_work_sync(&v->off_work);
	nk_vib_set(v, false);
	return 0;
}

static const struct of_device_id nk_vib_of_match[] = {
	{ .compatible = "nikel,mt6351-vibrator" },
	{ }
};
MODULE_DEVICE_TABLE(of, nk_vib_of_match);

static struct platform_driver nk_vib_driver = {
	.probe = nk_vib_probe,
	.remove = nk_vib_remove,
	.driver = {
		.name = "nikel-vibrator",
		.of_match_table = nk_vib_of_match,
	},
};
module_platform_driver(nk_vib_driver);

MODULE_DESCRIPTION("MT6351 vibrator for nikel");
MODULE_LICENSE("GPL");
