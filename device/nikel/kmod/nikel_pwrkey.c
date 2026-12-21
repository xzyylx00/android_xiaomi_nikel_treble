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
#include <linux/reboot.h>
#include <linux/delay.h>
#include <linux/notifier.h>

#define MT6351_TOPSTATUS	0x0220
#define TOPSTATUS_PWRKEY	BIT(1)
#define TOPSTATUS_HOMEKEY	BIT(2)

/*
 * MT6351 PMIC RTC block (behind PWRAP).  The vendor MT6797 power-off path
 * pulls the RTC BBPU (battery-backup power unit) low; PSCI SYSTEM_OFF does
 * not power this SoC down.
 */
#define MT6351_RTC_BBPU		0x4000
#define MT6351_RTC_AL_SEC	0x4018
#define MT6351_RTC_PDN1		0x402c
#define MT6351_RTC_CON		0x403e
#define MT6351_RTC_WRTGR	0x403c
#define MT6351_RTC_PROT		0x4036

#define RTC_BBPU_KEY		0x4300
#define RTC_BBPU_AUTO		BIT(3)
#define RTC_BBPU_PWREN		BIT(0)
#define RTC_BBPU_CBUSY		BIT(6)
#define RTC_BBPU_2SEC_EN	BIT(8)
#define RTC_BBPU_AUTO_PDN_SEL	BIT(6)
#define RTC_CON_F32KOB		BIT(5)
#define RTC_GPIO_USER_MASK	0x1f00
#define RTC_PROT_UNLOCK1	0x586a
#define RTC_PROT_UNLOCK2	0x9136
#define RTC_PDN1_RECOVERY_MASK	(3U << 4)
#define RTC_PDN1_RECOVERY		(1U << 4)

struct nk_pwr {
	struct device *dev;
	struct regmap *regmap;
	struct input_dev *input;
	struct delayed_work poll;
	struct notifier_block reboot_nb;
	bool pwr;
	bool home;
};

static void nk_rtc_trigger(struct regmap *regmap)
{
	unsigned int v;
	int i;

	regmap_write(regmap, MT6351_RTC_WRTGR, 1);
	for (i = 0; i < 100; i++) {
		if (regmap_read(regmap, MT6351_RTC_BBPU, &v))
			return;
		if (!(v & RTC_BBPU_CBUSY))
			return;
		usleep_range(100, 200);
	}
}

static void nk_rtc_unlock(struct regmap *regmap)
{
	regmap_write(regmap, MT6351_RTC_PROT, RTC_PROT_UNLOCK1);
	nk_rtc_trigger(regmap);
	regmap_write(regmap, MT6351_RTC_PROT, RTC_PROT_UNLOCK2);
	nk_rtc_trigger(regmap);
}

static int nk_pwr_reboot_notifier(struct notifier_block *nb,
				  unsigned long action, void *data)
{
	struct nk_pwr *p = container_of(nb, struct nk_pwr, reboot_nb);
	const char *cmd = data;
	unsigned int v;
	bool recovery;

	if (action != SYS_RESTART && action != SYS_POWER_OFF)
		return NOTIFY_DONE;

	/*
	 * MTK's LK reads RTC_PDN1 bits 4..5 to decide whether to boot the
	 * recovery image.  The old 3.18 kernel set them in arch_reset() for
	 * the "recovery" reboot command; the mainline PSCI/WDT restart path
	 * has no such hook, so write or clear the marker here.  Clearing it
	 * for every non-recovery restart (and poweroff) is important: LK
	 * does not consume the bits, and a stale marker would make every
	 * later "Reboot to System" boot recovery again.
	 */
	recovery = (action == SYS_RESTART && cmd && !strcmp(cmd, "recovery"));
	nk_rtc_unlock(p->regmap);
	if (!regmap_read(p->regmap, MT6351_RTC_PDN1, &v)) {
		v &= ~RTC_PDN1_RECOVERY_MASK;
		if (recovery)
			v |= RTC_PDN1_RECOVERY;
		regmap_write(p->regmap, MT6351_RTC_PDN1, v);
		nk_rtc_trigger(p->regmap);
		dev_info(p->dev, "RTC boot target %s (PDN1=%04x)\n",
			 recovery ? "recovery" : "system", v);
	}

	return NOTIFY_DONE;
}

static int nk_pwr_poweroff_prepare(struct sys_off_data *data)
{
	struct nk_pwr *p = data->cb_data;
	unsigned int v;

	dev_info(p->dev, "MT6351 RTC power-off prepare\n");
	nk_rtc_unlock(p->regmap);

	/* Disable the RTC two-second auto reboot and auto power-down bits. */
	if (!regmap_read(p->regmap, MT6351_RTC_AL_SEC, &v)) {
		v &= ~(RTC_BBPU_2SEC_EN | RTC_BBPU_AUTO_PDN_SEL);
		regmap_write(p->regmap, MT6351_RTC_AL_SEC, v);
		nk_rtc_trigger(p->regmap);
	}

	/* Stop the 32 kHz RTC GPIO export when nothing uses it. */
	if (!regmap_read(p->regmap, MT6351_RTC_PDN1, &v) &&
	    !(v & RTC_GPIO_USER_MASK)) {
		unsigned int con;

		if (!regmap_read(p->regmap, MT6351_RTC_CON, &con)) {
			regmap_write(p->regmap, MT6351_RTC_CON,
				     con | RTC_CON_F32KOB);
			nk_rtc_trigger(p->regmap);
		}
	}

	/* Pull PWRBB low: BBPU=0, AUTO=1, PWREN=1, key=0x43. */
	regmap_write(p->regmap, MT6351_RTC_BBPU,
		     RTC_BBPU_KEY | RTC_BBPU_AUTO | RTC_BBPU_PWREN);
	nk_rtc_trigger(p->regmap);
	dev_info(p->dev, "MT6351 RTC BBPU power-down written\n");

	/*
	 * A charger can keep the phone alive after BBPU is pulled low.  The
	 * vendor kernel waited ~100 ms and then reset into charger mode
	 * instead of leaving the UI/panel stuck forever.  Do the same here if
	 * the PMIC did not cut power.
	 */
	msleep(500);
	dev_emerg(p->dev, "MT6351 power-off did not cut power; resetting\n");
	emergency_restart();
	while (1)
		mdelay(1000);

	return NOTIFY_DONE;
}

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
	p->dev = &pdev->dev;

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

	ret = devm_register_sys_off_handler(&pdev->dev,
					    SYS_OFF_MODE_POWER_OFF_PREPARE,
					    SYS_OFF_PRIO_HIGH,
					    nk_pwr_poweroff_prepare, p);
	if (ret)
		dev_warn(&pdev->dev,
			 "cannot register RTC power-off handler: %d\n", ret);
	else
		dev_info(&pdev->dev, "MT6351 RTC power-off handler registered\n");

	p->reboot_nb.notifier_call = nk_pwr_reboot_notifier;
	ret = devm_register_reboot_notifier(&pdev->dev, &p->reboot_nb);
	if (ret)
		dev_warn(&pdev->dev,
			 "cannot register RTC reboot notifier: %d\n", ret);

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
