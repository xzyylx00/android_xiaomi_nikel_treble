// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_pwrkey - MT6351 PMIC power and "reset"/volume-up keys for nikel.
 *
 * The MT6351 exposes the debounced key states in TOPSTATUS (0x0220):
 *   bit 1 PWRKEY_DEB   (power key)
 *   bit 2 HOMEKEY_DEB  (the vendor's "reset key", wired to volume up)
 * 1 means released, 0 means pressed.  The PMIC interrupt line is not
 * modelled on this GKI port (no MT6351 irqchip), so poll the status bits
 * and feed a standard input device.
 *
 * The node is a child of the pwrap so the PMIC regmap comes from the
 * parent device.
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/input.h>
#include <linux/regmap.h>
#include <linux/of.h>
#include <linux/workqueue.h>

#define MT6351_TOPSTATUS	0x0220
#define TOPSTATUS_PWRKEY	BIT(1)
#define TOPSTATUS_HOMEKEY	BIT(2)

struct nk_pwr {
	struct regmap *regmap;
	struct input_dev *input;
	struct delayed_work poll;
	bool pwr;
	bool home;
};

static void nk_pwr_poll(struct work_struct *work)
{
	struct nk_pwr *p = container_of(to_delayed_work(work),
					struct nk_pwr, poll);
	unsigned int v = 0;
	bool pwr, home;

	if (regmap_read(p->regmap, MT6351_TOPSTATUS, &v))
		goto out;

	pwr = !(v & TOPSTATUS_PWRKEY);
	home = !(v & TOPSTATUS_HOMEKEY);

	if (pwr != p->pwr) {
		p->pwr = pwr;
		input_report_key(p->input, KEY_POWER, pwr);
		input_sync(p->input);
	}
	if (home != p->home) {
		p->home = home;
		input_report_key(p->input, KEY_VOLUMEUP, home);
		input_sync(p->input);
	}
out:
	schedule_delayed_work(&p->poll, msecs_to_jiffies(20));
}

static int nk_pwr_probe(struct platform_device *pdev)
{
	struct nk_pwr *p;
	unsigned int v = 0;
	int ret;

	p = devm_kzalloc(&pdev->dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;

	if (!pdev->dev.parent)
		return -EPROBE_DEFER;
	p->regmap = dev_get_regmap(pdev->dev.parent, NULL);
	if (!p->regmap)
		return -EPROBE_DEFER;

	p->input = devm_input_allocate_device(&pdev->dev);
	if (!p->input)
		return -ENOMEM;
	p->input->name = "nikel-pwrkey";
	p->input->id.bustype = BUS_HOST;
	p->input->id.vendor = 0x2454;
	p->input->id.product = 0x6797;
	p->input->id.version = 0x0001;
	input_set_capability(p->input, EV_KEY, KEY_POWER);
	input_set_capability(p->input, EV_KEY, KEY_VOLUMEUP);

	ret = input_register_device(p->input);
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "cannot register pwrkey input\n");

	if (!regmap_read(p->regmap, MT6351_TOPSTATUS, &v)) {
		p->pwr = !(v & TOPSTATUS_PWRKEY);
		p->home = !(v & TOPSTATUS_HOMEKEY);
		dev_info(&pdev->dev, "TOPSTATUS=%04x pwr=%d home=%d\n",
			 v, p->pwr, p->home);
	}

	INIT_DELAYED_WORK(&p->poll, nk_pwr_poll);
	schedule_delayed_work(&p->poll, msecs_to_jiffies(50));

	return 0;
}

static const struct of_device_id nk_pwr_of_match[] = {
	{ .compatible = "nikel,mt6351-pwrkey" },
	{ }
};
MODULE_DEVICE_TABLE(of, nk_pwr_of_match);

static struct platform_driver nk_pwr_driver = {
	.probe = nk_pwr_probe,
	.driver = {
		.name = "nikel-pwrkey",
		.of_match_table = nk_pwr_of_match,
	},
};
module_platform_driver(nk_pwr_driver);

MODULE_DESCRIPTION("MT6351 power/volume-up keys for nikel");
MODULE_LICENSE("GPL");
