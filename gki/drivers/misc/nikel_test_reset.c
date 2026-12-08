// SPDX-License-Identifier: GPL-2.0
/*
 * Temporary nikel first-stage beacon.  If the kernel reaches late_initcall,
 * trigger the MTK top-RGU software reset.  A quick reset proves the kernel
 * reached late init even when no UART/display console is available.
 */
#include <linux/init.h>
#include <linux/io.h>

#define NIKEL_RGU_BASE	0x10007000
#define NIKEL_RGU_MODE	0x00
#define NIKEL_RGU_SWRST	0x14
#define NIKEL_RGU_MODE_KEY_EN	0x22000001
#define NIKEL_RGU_SWRST_KEY	0x1209

static int __init nikel_test_reset_init(void)
{
	void __iomem *base;

	base = ioremap(NIKEL_RGU_BASE, 0x100);
	if (!base)
		return 0;

	writel(NIKEL_RGU_MODE_KEY_EN, base + NIKEL_RGU_MODE);
	writel(NIKEL_RGU_SWRST_KEY, base + NIKEL_RGU_SWRST);

	/* If the reset did not fire, keep the mapping alive. */
	return 0;
}
late_initcall(nikel_test_reset_init);
