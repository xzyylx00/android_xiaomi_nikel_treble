// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_keypad - MT6797 keypad (volume keys) for the Redmi Note 4.
 *
 * The vendor keypad controller at 0x10010000 fills KP_MEM1..5 with one
 * bit per key (0 = pressed, 1 = released) and exposes the hardware
 * debounce in KP_DEBOUNCE.  LK/preloader programme the column select and
 * leave the controller scanning, so this driver only has to poll the
 * state registers and translate the hardware keymap from the DT into
 * Linux key codes.  Polling (20 ms) avoids the vendor EINT/IRQ setup and
 * cannot storm.
 *
 * The keypad node in the live DT maps HW key 0 to KEY_VOLUMEDOWN; the
 * PMIC HOMEKEY (volume up) and PWRKEY (power) are handled by
 * nikel_pwrkey.ko.
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/input.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#define KP_MEM1		0x04
#define KP_DEBOUNCE	0x18
#define KP_EN		0x24

#define KPD_NUM_MEMS	5
#define KPD_NUM_KEYS	72

struct nk_kpd {
	void __iomem *base;
	struct input_dev *input;
	struct delayed_work poll;
	u16 state[KPD_NUM_MEMS];
	u16 keymap[KPD_NUM_KEYS];
};

static void nk_kpd_poll(struct work_struct *work)
{
	struct nk_kpd *k = container_of(to_delayed_work(work),
					struct nk_kpd, poll);
	u16 now[KPD_NUM_MEMS];
	int i, j;

	for (i = 0; i < KPD_NUM_MEMS; i++)
		now[i] = readw(k->base + KP_MEM1 + 4 * i);

	for (i = 0; i < KPD_NUM_MEMS; i++) {
		u16 change = now[i] ^ k->state[i];

		if (!change)
			continue;
		for (j = 0; j < 16; j++) {
			u16 code;

			if (!(change & BIT(j)))
				continue;
			code = k->keymap[(i << 4) + j];
			if (!code)
				continue;
			/* bit set = released */
			input_report_key(k->input, code, !(now[i] & BIT(j)));
			input_sync(k->input);
		}
		k->state[i] = now[i];
	}

	schedule_delayed_work(&k->poll, msecs_to_jiffies(20));
}

static int nk_kpd_probe(struct platform_device *pdev)
{
	struct nk_kpd *k;
	u32 map[KPD_NUM_KEYS] = { 0 };
	u32 debounce = 0x400;
	u32 n = KPD_NUM_KEYS;
	int i, ret;

	k = devm_kzalloc(&pdev->dev, sizeof(*k), GFP_KERNEL);
	if (!k)
		return -ENOMEM;

	k->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(k->base))
		return PTR_ERR(k->base);

	of_property_read_u32(pdev->dev.of_node, "mediatek,kpd-key-debounce",
			     &debounce);
	writew(debounce & 0x3fff, k->base + KP_DEBOUNCE);

	if (of_property_read_u32(pdev->dev.of_node, "mediatek,kpd-hw-map-num",
				 &n) || n > KPD_NUM_KEYS)
		n = KPD_NUM_KEYS;
	of_property_read_u32_array(pdev->dev.of_node,
				   "mediatek,kpd-hw-init-map", map, n);
	for (i = 0; i < KPD_NUM_KEYS; i++)
		k->keymap[i] = map[i];

	k->input = devm_input_allocate_device(&pdev->dev);
	if (!k->input)
		return -ENOMEM;
	k->input->name = "nikel-keypad";
	k->input->id.bustype = BUS_HOST;
	k->input->id.vendor = 0x2454;
	k->input->id.product = 0x6797;
	k->input->id.version = 0x0001;

	for (i = 0; i < KPD_NUM_KEYS; i++)
		if (k->keymap[i])
			input_set_capability(k->input, EV_KEY, k->keymap[i]);

	ret = input_register_device(k->input);
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "cannot register keypad input\n");

	for (i = 0; i < KPD_NUM_MEMS; i++)
		k->state[i] = readw(k->base + KP_MEM1 + 4 * i);

	/* Start scanning; LK already configured the column select.  Write the
	 * known-good value instead of read-modify-write: an unclocked read
	 * would put 0xffff back into KP_EN. */
	writew(1, k->base + KP_EN);

	dev_info(&pdev->dev, "keypad enabled, state %04x %04x %04x %04x %04x\n",
		 k->state[0], k->state[1], k->state[2], k->state[3],
		 k->state[4]);

	INIT_DELAYED_WORK(&k->poll, nk_kpd_poll);
	schedule_delayed_work(&k->poll, msecs_to_jiffies(50));

	return 0;
}

static const struct of_device_id nk_kpd_of_match[] = {
	{ .compatible = "mediatek,mt6797-keypad" },
	{ }
};
MODULE_DEVICE_TABLE(of, nk_kpd_of_match);

static struct platform_driver nk_kpd_driver = {
	.probe = nk_kpd_probe,
	.driver = {
		.name = "nikel-keypad",
		.of_match_table = nk_kpd_of_match,
	},
};
module_platform_driver(nk_kpd_driver);

MODULE_DESCRIPTION("MT6797 keypad (volume keys) for nikel");
MODULE_LICENSE("GPL");
