// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_sd_gpio - GPIO provider for the vendor MT6797 pinctrl node.
 *
 * The vendor device tree has two nodes describing the same pin controller:
 *
 *   /soc/pinctrl@10005000            (phandle 0x0a, "mediatek,mt6797-pinctrl")
 *   /soc/pinctrl-mainline@10005000   (phandle 0xd3, added by the port)
 *
 * The port's mainline pinctrl driver only understands the latter (five
 * named register ranges).  The vendor node has a single <reg> plus the
 * legacy "mediatek,pctl-regmap" syscon, so its probe fails:
 *
 *   mt6797-pinctrl 10005000.pinctrl: invalid resource (null)
 *   mt6797-pinctrl: probe of 10005000.pinctrl failed with error -22
 *
 * That leaves the vendor node without a gpio_chip.  The SD host's
 * cd-gpios = <&pio 67 0> still points at the vendor node, so
 * mmc_of_parse() -> mmc_gpiod_request_cd() returns -EPROBE_DEFER forever
 * and msdc1 never registers.  The independent "pinctrl-mainline" chip
 * cannot satisfy the reference because its phandle is different.
 *
 * This module binds the vendor pinctrl node and registers a small raw
 * gpio_chip for it.  Only the GPIO block (0x10005000) is used: mode, dir,
 * out and in registers all live there; the iocfg blocks are only needed
 * for pinconf, which the SD path never touches.  It deliberately does not
 * register a pinctrl device, so the port's mainline pinctrl instance stays
 * the one and only pin controller.
 *
 * Board quirk: the vendor DT wrote cd-gpios with flags 0 (active high) but
 * both the vendor 3.18 driver (cd_level = MSDC_CD_LOW) and the mainline
 * nikel DT (GPIO_ACTIVE_LOW) say card-present is a low level.  Since the
 * live DT cannot be edited, line 67 is reported logically inverted.  The
 * pad boots as EINT6, so the probe also switches it to GPIO mode and turns
 * on the input path and pull-up (the mainline pinctrl has no pinconf).
 */

#include <linux/clk.h>
#include <linux/clkdev.h>
#include <linux/gpio/driver.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#define NK_GPIO_NPINS		262
#define NK_CD_GPIO		67

/*
 * The vendor msdc1 node only lists <&infracfg CLK_INFRA_MSDC1> under the
 * name "msdc1-clock".  The ported mtk-sd driver asks for "source" (the
 * topckgen msdc30_1 mux) and "hclk" (the infracfg gate).  clk_get() falls
 * back to clkdev when the OF lookup returns -ENOENT, so aliases let the
 * built-in driver probe without touching the live DT.
 */
#define NK_MSDC1_DEV		"11240000.msdc1"

/* MT6797 GPIO block register layout (see pinctrl-mt6797.c). */
#define NK_REG_DIR		0x0000
#define NK_REG_DO		0x0100
#define NK_REG_DI		0x0200
#define NK_REG_MODE		0x0300
#define NK_REG_STRIDE		0x10

/*
 * GPIO67 pad configuration lives in IOCFG_R.  These are the offsets from
 * the vendor mt6797 gpio_cfg.h: IES/PU/PD bit 14, set at +4 and clear at
 * +8 relative to each base register.
 */
#define NK_IOCFG_R_BASE		0x10002800
#define NK_IOCFG_R_SIZE		0x400
#define NK_IOCFG_IES		0x010
#define NK_IOCFG_PD		0x0c0
#define NK_IOCFG_PU		0x0e0
#define NK_CD_PAD_BIT		14

struct nk_sd_gpio {
	void __iomem *base;
	void __iomem *iocfg_r;
	struct gpio_chip gc;
};

static inline u32 nk_dir_addr(unsigned int pin)
{
	return NK_REG_DIR + (pin / 32) * NK_REG_STRIDE;
}

static inline u32 nk_do_addr(unsigned int pin)
{
	return NK_REG_DO + (pin / 32) * NK_REG_STRIDE;
}

static inline u32 nk_di_addr(unsigned int pin)
{
	return NK_REG_DI + (pin / 32) * NK_REG_STRIDE;
}

static inline u32 nk_mode_addr(unsigned int pin)
{
	return NK_REG_MODE + (pin / 8) * NK_REG_STRIDE;
}

static inline u32 nk_pin_bit(unsigned int pin)
{
	return BIT(pin % 32);
}

static void nk_set_mode_gpio(struct nk_sd_gpio *priv, unsigned int pin)
{
	u32 addr = nk_mode_addr(pin);
	u32 shift = (pin % 8) * 4;
	u32 val = readl(priv->base + addr);

	val &= ~(0xf << shift);
	writel(val, priv->base + addr);
}

static int nk_gpio_get_direction(struct gpio_chip *gc, unsigned int pin)
{
	struct nk_sd_gpio *priv = gpiochip_get_data(gc);
	u32 val = readl(priv->base + nk_dir_addr(pin));

	return (val & nk_pin_bit(pin)) ?
		GPIO_LINE_DIRECTION_OUT : GPIO_LINE_DIRECTION_IN;
}

static int nk_gpio_direction_input(struct gpio_chip *gc, unsigned int pin)
{
	struct nk_sd_gpio *priv = gpiochip_get_data(gc);
	u32 addr = nk_dir_addr(pin);
	u32 val = readl(priv->base + addr);

	writel(val & ~nk_pin_bit(pin), priv->base + addr);
	return 0;
}

static int nk_gpio_direction_output(struct gpio_chip *gc, unsigned int pin,
				    int value)
{
	struct nk_sd_gpio *priv = gpiochip_get_data(gc);
	u32 addr = nk_dir_addr(pin);
	u32 val = readl(priv->base + addr);

	gc->set(gc, pin, value);
	writel(val | nk_pin_bit(pin), priv->base + addr);
	return 0;
}

static int nk_gpio_get(struct gpio_chip *gc, unsigned int pin)
{
	struct nk_sd_gpio *priv = gpiochip_get_data(gc);
	u32 val = readl(priv->base + nk_di_addr(pin));
	int level = !!(val & nk_pin_bit(pin));

	/* cd-gpios was written active-high; hardware is active-low. */
	if (pin == NK_CD_GPIO)
		return !level;

	return level;
}

static void nk_gpio_set(struct gpio_chip *gc, unsigned int pin, int value)
{
	struct nk_sd_gpio *priv = gpiochip_get_data(gc);
	u32 addr = nk_do_addr(pin);
	u32 val = readl(priv->base + addr);

	if (value)
		val |= nk_pin_bit(pin);
	else
		val &= ~nk_pin_bit(pin);

	writel(val, priv->base + addr);
}

/* MT6351 VMCH LDO (SD vmmc): CON0 at 0x0a2e, enable is bit 1. */
#define NK_MT6351_VMCH_CON0	0x0a2e

static struct clk *nk_src_clk;
static struct clk *nk_hclk_clk;

/*
 * The live msdc1 node has no vmmc-supply, so nothing ever enables the SD
 * card rail.  VEMC and VMC are left on by the bootloader, but VMCH reads
 * back disabled (0x1a60; EN bit 1 clear) and the card never answers CMD0.
 * Keep it on for as long as the board runs; the reference mainline DT uses
 * the same VMCH rail as vmmc-supply.
 */
static void nk_enable_vmch(void)
{
	struct platform_device *pwrap;
	struct device_node *np;
	struct regmap *map;
	unsigned int val = 0;

	np = of_find_node_by_path("/soc/pwrap@1000d000");
	if (!np)
		np = of_find_node_by_path("/pwrap@1000d000");
	if (!np) {
		pr_warn("nikel-sd-gpio: pwrap node not found, VMCH untouched\n");
		return;
	}

	pwrap = of_find_device_by_node(np);
	of_node_put(np);
	if (!pwrap) {
		pr_warn("nikel-sd-gpio: pwrap device not found, VMCH untouched\n");
		return;
	}

	map = dev_get_regmap(&pwrap->dev, NULL);
	if (!map) {
		pr_warn("nikel-sd-gpio: pwrap regmap missing, VMCH untouched\n");
		put_device(&pwrap->dev);
		return;
	}

	regmap_read(map, NK_MT6351_VMCH_CON0, &val);
	pr_info("nikel-sd-gpio: VMCH CON0 before=0x%04x\n", val);
	regmap_update_bits(map, NK_MT6351_VMCH_CON0, BIT(1), BIT(1));
	regmap_read(map, NK_MT6351_VMCH_CON0, &val);
	pr_info("nikel-sd-gpio: VMCH CON0 after=0x%04x\n", val);

	put_device(&pwrap->dev);
}

static void nk_register_msdc1_clocks(void)
{
	struct device_node *np;
	struct clk *parent;
	int ret;

	if (nk_src_clk && nk_hclk_clk)
		return;

	/* The vendor bus is top-level: /mtk-msdc.0/msdc1@11240000. */
	np = of_find_node_by_path("/mtk-msdc.0/msdc1@11240000");
	if (!np)
		np = of_find_node_by_path("/soc/mtk-msdc.0/msdc1@11240000");
	if (!np) {
		pr_warn("nikel-sd-gpio: msdc1 node not found for clock aliases\n");
		return;
	}

	/* clocks[0] is <&infracfg CLK_INFRA_MSDC1>, the hclk gate. */
	nk_hclk_clk = of_clk_get(np, 0);
	of_node_put(np);
	if (IS_ERR(nk_hclk_clk)) {
		pr_warn("nikel-sd-gpio: msdc1 hclk lookup failed (%ld)\n",
			PTR_ERR(nk_hclk_clk));
		nk_hclk_clk = NULL;
		return;
	}

	/* Its parent is the topckgen msdc30_1 mux, i.e. "source". */
	parent = clk_get_parent(nk_hclk_clk);
	if (!IS_ERR_OR_NULL(parent))
		nk_src_clk = parent;
	else
		nk_src_clk = nk_hclk_clk;

	ret = clk_register_clkdev(nk_hclk_clk, "hclk", NK_MSDC1_DEV);
	pr_info("nikel-sd-gpio: msdc1 hclk alias (%s), rate %lu\n",
		ret ? "failed" : "ok", clk_get_rate(nk_hclk_clk));

	ret = clk_register_clkdev(nk_src_clk, "source", NK_MSDC1_DEV);
	pr_info("nikel-sd-gpio: msdc1 source alias (%s), rate %lu\n",
		ret ? "failed" : "ok", clk_get_rate(nk_src_clk));
}

static int nk_sd_gpio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct nk_sd_gpio *priv;
	struct resource *res;
	int ret;

	/*
	 * Only take the legacy vendor node.  The mainline node has reg-names
	 * and is owned by the real pinctrl driver; if it ever ends up
	 * unbound we must not steal it.
	 */
	if (!np || of_find_property(np, "reg-names", NULL))
		return -ENODEV;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	/*
	 * The very same range is also described by the vendor
	 * "mediatek,mt6797-pctl-a-syscfg" syscon, which has already claimed
	 * the region.  Map it shared: ioremap does not take the resource.
	 */
	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;

	priv->base = devm_ioremap(dev, res->start, resource_size(res));
	if (!priv->base)
		return dev_err_probe(dev, -ENOMEM, "cannot map GPIO block\n");

	/* Make sure the card-detect pad is in GPIO mode (it boots as EINT6). */
	nk_set_mode_gpio(priv, NK_CD_GPIO);

	/*
	 * The mainline MT6797 pinctrl has no pinconf, so the pad keeps
	 * whatever IES/pull the bootloader left.  Enable the input and the
	 * pull-up explicitly; IOCFG_R is already mapped by the mainline
	 * pinctrl, so map it shared and never claim the region.
	 */
	priv->iocfg_r = devm_ioremap(dev, NK_IOCFG_R_BASE, NK_IOCFG_R_SIZE);
	if (priv->iocfg_r) {
		u32 v;

		v = readl(priv->iocfg_r + NK_IOCFG_IES);
		writel(v | BIT(NK_CD_PAD_BIT), priv->iocfg_r + NK_IOCFG_IES);
		v = readl(priv->iocfg_r + NK_IOCFG_PU);
		writel(v | BIT(NK_CD_PAD_BIT), priv->iocfg_r + NK_IOCFG_PU);
		v = readl(priv->iocfg_r + NK_IOCFG_PD);
		writel(v & ~BIT(NK_CD_PAD_BIT), priv->iocfg_r + NK_IOCFG_PD);
	}

	priv->gc.label = "nikel-sd-cd";
	priv->gc.parent = dev;
	priv->gc.owner = THIS_MODULE;
	priv->gc.base = -1;
	priv->gc.ngpio = NK_GPIO_NPINS;
	priv->gc.get_direction = nk_gpio_get_direction;
	priv->gc.direction_input = nk_gpio_direction_input;
	priv->gc.direction_output = nk_gpio_direction_output;
	priv->gc.get = nk_gpio_get;
	priv->gc.set = nk_gpio_set;

	/* Power the card slot, then provide the clocks the host asks for. */
	nk_enable_vmch();
	nk_register_msdc1_clocks();

	ret = devm_gpiochip_add_data(dev, &priv->gc, priv);
	if (ret)
		return dev_err_probe(dev, ret, "gpiochip registration failed\n");

	dev_info(dev, "registered %u GPIO lines (SD card-detect GPIO%u, active low)\n",
		 NK_GPIO_NPINS, NK_CD_GPIO);

	return 0;
}

static const struct of_device_id nk_sd_gpio_of_match[] = {
	{ .compatible = "mediatek,mt6797-pinctrl" },
	{ }
};
MODULE_DEVICE_TABLE(of, nk_sd_gpio_of_match);

static struct platform_driver nk_sd_gpio_driver = {
	.probe = nk_sd_gpio_probe,
	.driver = {
		.name = "nikel-sd-gpio",
		.of_match_table = nk_sd_gpio_of_match,
	},
};
module_platform_driver(nk_sd_gpio_driver);

MODULE_DESCRIPTION("MT6797 vendor pinctrl GPIO provider for nikel SD card detect");
MODULE_LICENSE("GPL");
MODULE_AUTHOR("nikel GKI port");
