// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_backlight - NT35532 panel backlight for the Redmi Note 4 (nikel).
 *
 * The stock DT describes the LCD LED as
 *
 *     led@6 {
 *         compatible = "mediatek,lcd-backlight";
 *         pwm_config = <0 0 0 0 0>;
 *         led_mode = <4>;          // MT65XX_LED_MODE_CUST_LCM
 *         data = <0>;
 *     };
 *
 * led_mode 4 is CUST_LCM, not PWM and not PMIC ISINK.  The vendor LED
 * driver therefore calls mtkfb_set_backlight_level() ->
 * primary_display_setbacklight() -> disp_lcm_set_backlight() ->
 * nt35532_fhd_boe_vdo_lcm.c:lcm_setbacklight_cmdq().  That function:
 *
 *   1. drives GPIO50 high (mtkfb pinctrl "lcd_backlight_en_gpio_high")
 *   2. sends DCS short write 0x51 with one parameter, 0..255
 *
 * On MT6797 the panel is in SYNC_PULSE_VDO_MODE (video mode).  The vendor
 * DSI driver sends DCS commands in video mode through the "VM command"
 * registers, not through the normal DSI command queue:
 *
 *     DSI_VM_CMD_CON (DSI0 + 0x130)
 *         bit  0     VM_CMD_EN
 *         bit  5     TS_VFP_EN          (send during vertical front porch)
 *         bits 8..15 CM_DATA_ID          0x15 = DCS short write, 1 param
 *         bits 16..23 CM_DATA_0          0x51
 *         bits 24..31 CM_DATA_1          brightness (0..255)
 *     DSI_START (DSI0 + 0x000)
 *         bit 16     VM_CMD_START       (pulse 0 then 1)
 *
 * LK leaves DSI0, the MIPI PHY and the panel initialised and running.  The
 * GKI kernel has no MT6797 DSI/DRM driver, so this module only touches the
 * VM-command window and the backlight-enable pad.  It does not reset, clock
 * or re-initialise the DSI controller.
 *
 * sysfs: /sys/class/backlight/nikel/{brightness,max_brightness}
 *
 * Runtime brightness changes go through the same polled VM-command
 * sequence the first-stage display bring-up uses: program VM_CMD_CON,
 * clear VM_CMD_DONE, pulse VM_CMD_START, wait for VM_CMD_DONE with
 * interrupts masked, then drop the trigger.  LK leaves DSI0 running and
 * Linux has no DSI0 interrupt handler, so interrupts stay masked and the
 * command is completed by polling; no vendor DSI driver is needed.
 *
 * The module is a loadable driver with no exported symbols and no KMI
 * changes.  It is intentionally usable both as a module and built-in.
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>

/* MT6797 GPIO controller (same layout used by nikel_leds/nikel_flashlight). */
#define NK_GPIO_BASE		0x10005000UL

/* DSI0 controller window, as described by dsi0@1401c000 in mt6797.dtsi. */
#define NK_DSI_BASE		0x1401c000UL
#define NK_DSI_SIZE		0x1000

#define DSI_START		0x0000
#define DSI_INTEN		0x0008
#define DSI_INTSTA		0x000c
#define DSI_MODE_CTRL		0x0014
#define DSI_CMDQ_SIZE		0x0060
#define DSI_CMDQ_DATA0		0x0200
#define DSI_VM_CMD_CON		0x0130

#define DSI_START_VM_CMD	BIT(16)
#define DSI_START_DSI		BIT(0)
#define DSI_INTSTA_BUSY		BIT(31)
#define DSI_INTSTA_VM_CMD_DONE	BIT(5)

#define DSI_MODE_MASK		0x3
#define DSI_MODE_CMD		0
#define DSI_MODE_VDO		1

#define DSI_VM_CMD_EN		BIT(0)
#define DSI_VM_CMD_LONG_PKT	BIT(1)
#define DSI_VM_CMD_TS_VFP_EN	BIT(5)
#define DSI_VM_CMD_ID_MASK	(0xffu << 8)
#define DSI_VM_CMD_DATA0_MASK	(0xffu << 16)
#define DSI_VM_CMD_DATA1_MASK	(0xffu << 24)

#define DCS_SET_BRIGHTNESS	0x51
#define DCS_SHORT_WRITE_1	0x15

#define NK_MAX_BRIGHTNESS	255
#define NK_MIN_BRIGHTNESS	16
#define NK_DEFAULT_BRIGHTNESS	200
#define NK_DEFAULT_EN_GPIO	50

struct nk_backlight {
	struct device *dev;
	struct backlight_device *bd;
	void __iomem *dsi;
	void __iomem *gpio;
	u32 en_gpio;
	u32 en_gpio_base;
	u32 last_level;
	struct mutex lock;
};

static inline u32 nk_gpio_dir_off(u32 pin)
{
	return (pin / 32) * 0x10;
}

static inline u32 nk_gpio_dout_off(u32 pin)
{
	return 0x100 + (pin / 32) * 0x10;
}

static inline u32 nk_gpio_mode_off(u32 pin)
{
	return 0x300 + (pin / 8) * 0x10;
}

/* Drive an MT6797 pad as GPIO output.  LK already muxed GPIO50 to GPIO
 * mode, but doing it again is harmless and makes the driver independent of
 * the bootloader's pinctrl state. */
static void nk_gpio_out(struct nk_backlight *bl, int value)
{
	u32 pin = bl->en_gpio;
	u32 sh = (pin % 8) * 4;
	u32 bit = BIT(pin % 32);
	u32 v;

	v = readl(bl->gpio + nk_gpio_mode_off(pin));
	v = (v & ~(0xfu << sh)) | (0u << sh);
	writel(v, bl->gpio + nk_gpio_mode_off(pin));

	writel(readl(bl->gpio + nk_gpio_dir_off(pin)) | bit,
	       bl->gpio + nk_gpio_dir_off(pin));

	v = readl(bl->gpio + nk_gpio_dout_off(pin));
	if (value)
		v |= bit;
	else
		v &= ~bit;
	writel(v, bl->gpio + nk_gpio_dout_off(pin));
}

/* Video-mode DCS write through the VM command window.  The first-stage
 * bring-up uses this exact sequence (disp_dsi_vm_write): program the
 * command, clear VM_CMD_DONE, pulse VM_CMD_START, poll VM_CMD_DONE with
 * interrupts masked, then drop the trigger. */
static void nk_dsi_vm_write(struct nk_backlight *bl, u8 cmd, u8 data)
{
	u32 con;
	u32 start;
	bool done = false;
	int i;

	con = readl(bl->dsi + DSI_VM_CMD_CON);
	con &= ~(DSI_VM_CMD_LONG_PKT | DSI_VM_CMD_ID_MASK |
		 DSI_VM_CMD_DATA0_MASK | DSI_VM_CMD_DATA1_MASK);
	con |= DSI_VM_CMD_EN | DSI_VM_CMD_TS_VFP_EN;
	con |= ((u32)DCS_SHORT_WRITE_1 << 8);
	con |= ((u32)cmd << 16);
	con |= ((u32)data << 24);
	writel(con, bl->dsi + DSI_VM_CMD_CON);

	writel(readl(bl->dsi + DSI_INTSTA) & ~DSI_INTSTA_VM_CMD_DONE,
	       bl->dsi + DSI_INTSTA);
	/* Pulse only VM_CMD_START; DSI_START (bit 0) is the running video
	 * engine and must stay set. */
	start = readl(bl->dsi + DSI_START);
	start &= ~DSI_START_VM_CMD;
	writel(start, bl->dsi + DSI_START);
	start |= DSI_START_VM_CMD;
	writel(start, bl->dsi + DSI_START);
	for (i = 0; i < 100; i++) {
		if (readl(bl->dsi + DSI_INTSTA) & DSI_INTSTA_VM_CMD_DONE) {
			done = true;
			break;
		}
		usleep_range(1000, 1100);
	}
	writel(readl(bl->dsi + DSI_START) & ~DSI_START_VM_CMD,
	       bl->dsi + DSI_START);
	if (!done)
		dev_warn_ratelimited(bl->dev, "DSI VM command %02x timed out\n", cmd);
}

/* Command-mode fallback: normal DSI command queue.  nikel's panel is in
 * video mode, but this keeps the driver usable if LK ever leaves DSI in
 * command mode. */
static void nk_dsi_cmdq_write(struct nk_backlight *bl, u8 cmd, u8 data)
{
	u32 t0;
	u32 start;
	int i;

	/* DSI_T0_INS: CONFG:8, Data_ID:8, Data0:8, Data1:8 */
	t0 = ((u32)DCS_SHORT_WRITE_1 << 8) |
	     ((u32)cmd << 16) |
	     ((u32)data << 24);
	writel(t0, bl->dsi + DSI_CMDQ_DATA0);
	writel(1, bl->dsi + DSI_CMDQ_SIZE);

	start = readl(bl->dsi + DSI_START);
	start &= ~DSI_START_DSI;
	writel(start, bl->dsi + DSI_START);
	start |= DSI_START_DSI;
	writel(start, bl->dsi + DSI_START);

	/* Bounded poll; in command mode BUSY clears after the packet. */
	for (i = 0; i < 1000; i++) {
		if (!(readl(bl->dsi + DSI_INTSTA) & DSI_INTSTA_BUSY))
			break;
		udelay(10);
	}
}

static void nk_backlight_write(struct nk_backlight *bl, u32 level)
{
	u32 mode;

	if (level > NK_MAX_BRIGHTNESS)
		level = NK_MAX_BRIGHTNESS;

	/* Match lcm_setbacklight_cmdq: rail on before a non-zero level, rail
	 * off first for level 0. */
	if (level)
		nk_gpio_out(bl, 1);
	else
		nk_gpio_out(bl, 0);

	mode = readl(bl->dsi + DSI_MODE_CTRL) & DSI_MODE_MASK;
	if (mode == DSI_MODE_CMD) {
		nk_dsi_cmdq_write(bl, DCS_SET_BRIGHTNESS, (u8)level);
	} else {
		if (!level)
			usleep_range(30000, 31000);
		nk_dsi_vm_write(bl, DCS_SET_BRIGHTNESS, (u8)level);
	}

	bl->last_level = level;
}

/* A brightness or blanking change from the backlight class: send the new
 * level through the polled DSI VM command. */
static int nk_backlight_update_status(struct backlight_device *bd)
{
	struct nk_backlight *bl = bl_get_data(bd);
	u32 level = bd->props.brightness;

	if (bd->props.power != FB_BLANK_UNBLANK ||
	    bd->props.fb_blank != FB_BLANK_UNBLANK)
		level = 0;
	else if (level < NK_MIN_BRIGHTNESS)
		level = NK_MIN_BRIGHTNESS;
	level = min(level, (u32)NK_MAX_BRIGHTNESS);

	mutex_lock(&bl->lock);
	if (level != bl->last_level)
		nk_backlight_write(bl, level);
	mutex_unlock(&bl->lock);
	return 0;
}

static const struct backlight_ops nk_backlight_ops = {
	.update_status = nk_backlight_update_status,
};

/* Writable so the framework and Lights HAL (both run as system) can set the
 * level; runtime writes use the polled VM command above. */
static const struct attribute nk_brightness_attr = {
	.name = "brightness",
	.mode = 0666,
};

static const struct attribute nk_max_brightness_attr = {
	.name = "max_brightness",
	.mode = 0444,
};

static int nk_backlight_probe(struct platform_device *pdev)
{
	struct device_node *np = pdev->dev.of_node;
	struct backlight_properties props = { 0 };
	struct nk_backlight *bl;
	struct resource *res;
	u32 level = NK_DEFAULT_BRIGHTNESS;
	u32 mode;

	bl = devm_kzalloc(&pdev->dev, sizeof(*bl), GFP_KERNEL);
	if (!bl)
		return -ENOMEM;

	bl->dev = &pdev->dev;
	mutex_init(&bl->lock);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return dev_err_probe(&pdev->dev, -EINVAL,
				     "missing DSI0 reg resource\n");

	/* Plain ioremap, not ioremap_resource: DSI0 is already owned and
	 * running from LK, and there is no Linux display driver to claim it. */
	bl->dsi = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	if (!bl->dsi)
		return dev_err_probe(&pdev->dev, -ENOMEM,
				     "cannot map DSI0 registers\n");

	bl->en_gpio = NK_DEFAULT_EN_GPIO;
	bl->en_gpio_base = NK_GPIO_BASE;
	of_property_read_u32(np, "nikel,enable-pin", &bl->en_gpio);
	of_property_read_u32(np, "gpio-base", &bl->en_gpio_base);

	/* Start at the compiled 200/255; the stock DT's 128 is ignored. */
	level = NK_DEFAULT_BRIGHTNESS;

	bl->gpio = devm_ioremap(&pdev->dev, bl->en_gpio_base, 0x1000);
	if (!bl->gpio)
		return dev_err_probe(&pdev->dev, -ENOMEM,
				     "cannot map GPIO controller\n");

	/* No Linux DSI interrupt handler: keep them masked and clear any
	 * latched VM_CMD_DONE before the first command. */
	writel(0, bl->dsi + DSI_INTEN);
	writel(readl(bl->dsi + DSI_INTSTA) & ~DSI_INTSTA_VM_CMD_DONE,
	       bl->dsi + DSI_INTSTA);

	mode = readl(bl->dsi + DSI_MODE_CTRL) & DSI_MODE_MASK;
	dev_info(&pdev->dev,
		 "DSI mode=%u vm_cmd=%08x start=%08x; GPIO%u backlight\n",
		 mode, readl(bl->dsi + DSI_VM_CMD_CON),
		 readl(bl->dsi + DSI_START), bl->en_gpio);

	props.type = BACKLIGHT_RAW;
	props.max_brightness = NK_MAX_BRIGHTNESS;
	props.brightness = min(level, (u32)NK_MAX_BRIGHTNESS);
	props.power = FB_BLANK_UNBLANK;
	props.fb_blank = FB_BLANK_UNBLANK;

	bl->bd = devm_backlight_device_register(&pdev->dev, "nikel",
						&pdev->dev, bl,
						&nk_backlight_ops, &props);
	if (IS_ERR(bl->bd))
		return dev_err_probe(&pdev->dev, PTR_ERR(bl->bd),
				     "cannot register backlight\n");

	(void)sysfs_chmod_file(&bl->bd->dev.kobj, &nk_brightness_attr, 0666);
	(void)sysfs_chmod_file(&bl->bd->dev.kobj, &nk_max_brightness_attr, 0444);

	/* Initial level; later changes come through update_status(). */
	mutex_lock(&bl->lock);
	nk_backlight_write(bl, bl->bd->props.brightness);
	mutex_unlock(&bl->lock);

	platform_set_drvdata(pdev, bl);
	return 0;
}

static const struct of_device_id nk_backlight_of_match[] = {
	{ .compatible = "nikel,nt35532-backlight" },
	{ }
};
MODULE_DEVICE_TABLE(of, nk_backlight_of_match);

static struct platform_driver nk_backlight_driver = {
	.probe = nk_backlight_probe,
	.driver = {
		.name = "nikel-backlight",
		.of_match_table = nk_backlight_of_match,
	},
};
module_platform_driver(nk_backlight_driver);

MODULE_DESCRIPTION("NT35532 DSI backlight (DCS 0x51 + GPIO50) for nikel");
MODULE_LICENSE("GPL");
