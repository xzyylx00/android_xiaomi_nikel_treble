// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_leds - button backlight for the Redmi Note 4 (nikel).
 *
 * The capacitive key backlight is a single GPIO (252, active high).  The
 * vendor pinctrl block also lists the pin as fusb340_sel, and the USB-C
 * pinctrl state claims it, so pinctrl_select_state() cannot be used;
 * drive the pad directly, the sequence that was verified on the device.
 *
 * Provides /sys/class/leds/button-backlight/brightness (0 or 255).
 * Until a lights HAL exists, the driver turns the keys on at probe time,
 * matching the always-on display console.
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/leds.h>
#include <linux/io.h>
#include <linux/of.h>

#define GPIO_BASE	0x10005000UL
#define BUTTON_GPIO	252

/* Let adb shell (uid 2000) drive the LED until a lights HAL exists. */
static const struct attribute nk_brightness_attr = {
	.name = "brightness",
	.mode = 0666,
};

struct nk_led {
	void __iomem *gpio;
	struct led_classdev cdev;
	u32 pin;
};

static inline u32 nk_rd(void __iomem *base, u32 off)
{
	return readl(base + off);
}

static inline void nk_wr(void __iomem *base, u32 off, u32 v)
{
	writel(v, base + off);
}

static void nk_gpio_out(void __iomem *base, u32 pin, int val)
{
	u32 dir_off = (pin / 32) * 0x10;
	u32 out_off = 0x100 + (pin / 32) * 0x10;
	u32 mode_off = 0x300 + (pin / 8) * 0x10;
	u32 sh = (pin % 8) * 4;
	u32 bit = BIT(pin % 32);
	u32 v;

	/* mode 0 = GPIO */
	v = nk_rd(base, mode_off);
	v = (v & ~(0xfu << sh)) | (0u << sh);
	nk_wr(base, mode_off, v);

	nk_wr(base, dir_off, nk_rd(base, dir_off) | bit);

	v = nk_rd(base, out_off);
	if (val)
		v |= bit;
	else
		v &= ~bit;
	nk_wr(base, out_off, v);
}

static void nk_btn_brightness(struct led_classdev *cdev,
			      enum led_brightness value)
{
	struct nk_led *led = container_of(cdev, struct nk_led, cdev);

	nk_gpio_out(led->gpio, led->pin, value ? 1 : 0);
}

static int nk_led_probe(struct platform_device *pdev)
{
	struct nk_led *led;
	int ret;

	led = devm_kzalloc(&pdev->dev, sizeof(*led), GFP_KERNEL);
	if (!led)
		return -ENOMEM;

	led->gpio = devm_ioremap(&pdev->dev, GPIO_BASE, 0x1000);
	if (!led->gpio)
		return -ENOMEM;

	led->pin = BUTTON_GPIO;
	led->cdev.name = "button-backlight";
	led->cdev.max_brightness = 255;
	led->cdev.brightness_set = nk_btn_brightness;
	led->cdev.brightness = 255;
	led->cdev.flags = LED_CORE_SUSPENDRESUME;

	ret = devm_led_classdev_register(&pdev->dev, &led->cdev);
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "cannot register button backlight\n");

	led_set_brightness(&led->cdev, 255);
	(void)sysfs_chmod_file(&led->cdev.dev->kobj, &nk_brightness_attr, 0666);
	dev_info(&pdev->dev, "button backlight on GPIO%u\n", led->pin);

	return 0;
}

static const struct of_device_id nk_led_of_match[] = {
	{ .compatible = "mediatek,button-backlight" },
	{ }
};
MODULE_DEVICE_TABLE(of, nk_led_of_match);

static struct platform_driver nk_led_driver = {
	.probe = nk_led_probe,
	.driver = {
		.name = "nikel-button-led",
		.of_match_table = nk_led_of_match,
	},
};
module_platform_driver(nk_led_driver);

MODULE_DESCRIPTION("Button backlight (GPIO252) for nikel");
MODULE_LICENSE("GPL");
