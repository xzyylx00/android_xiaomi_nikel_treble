// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_sd_pad - contingency pad configuration for msdc1.
 *
 * The 6.6 nikel_pad_init() runs for every MT6797 host but writes the
 * MSDC0/eMMC IOCFG_B offsets.  The MSDC1-specific fields are:
 *
 *   IES    0x10002420  bits 25..30        0x3f
 *   TDSEL  0x100024c0  bits 16..27        0xccc  (3.3 V)
 *   RDSEL  0x100024a0  bits 8..25         0xc30c (3.3 V)
 *   DRV    0x100024b0  CMD 21..23, DAT 24..26, CLK 27..29, BIAS 16..20
 *   SMT    0x10002830  bits 0..2          0x7
 *
 * It also puts GPIO129..134 (MSDC1_CMD/DAT0..3/CLK) into function 1,
 * which is what the reference mainline mmc1_pins state does.  Pull/bias is
 * still whatever the bootloader left; the reference mainline sets pull-up on
 * CMD/DAT and pull-down on CLK (a p21 pinctrl change would do that properly).
 *
 * Load with msdc1 unbound (or before nikel_sd_gpio) and then bind.  The
 * module saves the original register values and restores them on unload.
 * This is a contingency only; it is not part of the base SD ramdisk.
 */

#include <linux/io.h>
#include <linux/module.h>

#define IOCFG_B_BASE	0x10002400UL
#define IOCFG_R_BASE	0x10002800UL
#define GPIO_BASE	0x10005000UL

#define OFF_IES		0x020
#define OFF_RDSEL	0x0a0
#define OFF_TDSEL	0x0c0
#define OFF_DRV		0x1b0
#define OFF_SMT		0x030	/* in IOCFG_R */

#define MASK_IES	(0x3fu << 25)
#define MASK_RDSEL	(0x3ffffu << 8)
#define MASK_TDSEL	(0xfffu << 16)
#define MASK_DRV_CMD	(0x7u << 21)
#define MASK_DRV_DAT	(0x7u << 24)
#define MASK_DRV_CLK	(0x7u << 27)
#define MASK_DRV_BIAS	(0x1fu << 16)
#define MASK_SMT	0x7u

static int tdsel = 0xccc;
static int rdsel = 0xc30c;
static int drv = 6;
static int bias = 5;
static int do_mux = 1;
module_param(tdsel, int, 0444);
module_param(rdsel, int, 0444);
module_param(drv, int, 0444);
module_param(bias, int, 0444);
module_param(do_mux, int, 0444);

static void __iomem *iocfg_b;
static void __iomem *iocfg_r;
static void __iomem *gpio;

static u32 orig_ies, orig_rdsel, orig_tdsel, orig_drv, orig_smt, orig_mode;

static void rmw(void __iomem *base, u32 off, u32 mask, u32 val)
{
	u32 v = readl(base + off);
	u32 shift = __ffs(mask);

	writel((v & ~mask) | ((val << shift) & mask), base + off);
}

static int __init nk_sd_pad_init(void)
{
	u32 mode;

	iocfg_b = ioremap(IOCFG_B_BASE, 0x400);
	iocfg_r = ioremap(IOCFG_R_BASE, 0x400);
	gpio = ioremap(GPIO_BASE, 0x1000);
	if (!iocfg_b || !iocfg_r || !gpio) {
		pr_err("nikel-sd-pad: ioremap failed\n");
		goto err;
	}

	orig_ies = readl(iocfg_b + OFF_IES);
	orig_rdsel = readl(iocfg_b + OFF_RDSEL);
	orig_tdsel = readl(iocfg_b + OFF_TDSEL);
	orig_drv = readl(iocfg_b + OFF_DRV);
	orig_smt = readl(iocfg_r + OFF_SMT);

	rmw(iocfg_b, OFF_IES, MASK_IES, 0x3f);
	rmw(iocfg_b, OFF_RDSEL, MASK_RDSEL, rdsel);
	rmw(iocfg_b, OFF_TDSEL, MASK_TDSEL, tdsel);
	rmw(iocfg_b, OFF_DRV, MASK_DRV_CMD, drv);
	rmw(iocfg_b, OFF_DRV, MASK_DRV_DAT, drv);
	rmw(iocfg_b, OFF_DRV, MASK_DRV_CLK, drv);
	rmw(iocfg_b, OFF_DRV, MASK_DRV_BIAS, bias);
	rmw(iocfg_r, OFF_SMT, MASK_SMT, MASK_SMT);

	if (do_mux) {
		/* pins 129..134 are nibbles 1..6 of the mode word at 0x400 */
		mode = readl(gpio + 0x400);
		orig_mode = mode;
		mode &= ~(0xfu << 4);
		mode |= (1u << 4);	/* 129 */
		mode &= ~(0xfu << 8);
		mode |= (1u << 8);	/* 130 */
		mode &= ~(0xfu << 12);
		mode |= (1u << 12);	/* 131 */
		mode &= ~(0xfu << 16);
		mode |= (1u << 16);	/* 132 */
		mode &= ~(0xfu << 20);
		mode |= (1u << 20);	/* 133 */
		mode &= ~(0xfu << 24);
		mode |= (1u << 24);	/* 134 */
		writel(mode, gpio + 0x400);
	}

	pr_info("nikel-sd-pad: IES %08x->%08x TDSEL %08x->%08x RDSEL %08x->%08x DRV %08x->%08x SMT %08x->%08x\n",
		orig_ies, readl(iocfg_b + OFF_IES),
		orig_tdsel, readl(iocfg_b + OFF_TDSEL),
		orig_rdsel, readl(iocfg_b + OFF_RDSEL),
		orig_drv, readl(iocfg_b + OFF_DRV),
		orig_smt, readl(iocfg_r + OFF_SMT));
	if (do_mux)
		pr_info("nikel-sd-pad: mode %08x->%08x (GPIO129..134 mux 1)\n",
			orig_mode, readl(gpio + 0x400));

	return 0;

err:
	if (iocfg_b)
		iounmap(iocfg_b);
	if (iocfg_r)
		iounmap(iocfg_r);
	if (gpio)
		iounmap(gpio);
	return -ENOMEM;
}

static void __exit nk_sd_pad_exit(void)
{
	if (iocfg_b) {
		writel(orig_ies, iocfg_b + OFF_IES);
		writel(orig_rdsel, iocfg_b + OFF_RDSEL);
		writel(orig_tdsel, iocfg_b + OFF_TDSEL);
		writel(orig_drv, iocfg_b + OFF_DRV);
		iounmap(iocfg_b);
	}
	if (iocfg_r) {
		writel(orig_smt, iocfg_r + OFF_SMT);
		iounmap(iocfg_r);
	}
	if (gpio) {
		if (do_mux)
			writel(orig_mode, gpio + 0x400);
		iounmap(gpio);
	}
}

module_init(nk_sd_pad_init);
module_exit(nk_sd_pad_exit);

MODULE_DESCRIPTION("MSDC1 pad contingency for nikel SD");
MODULE_LICENSE("GPL");
MODULE_AUTHOR("nikel GKI port");
