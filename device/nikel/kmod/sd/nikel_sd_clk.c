// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_sd_clk - optional 182 MHz source for msdc1.
 *
 * The live vendor DT says clk_src = 2, which the 3.18 driver documents as a
 * 200 MHz source for msdc1/2/3.  The 6.6 mtk-sd driver ignores clk_src and
 * never programs the source mux; the bootloader leaves msdc30_1_sel on
 * msdcpll_d2 = 768 MHz.  The vendor msdc1 source table only goes up to
 * 208 MHz (26/208/200/182/182/136/156/48/91), so 768 MHz is far outside the
 * documented working range.
 *
 * This module switches msdc30_1_sel to syspll2_d2 = 182 MHz (vendor
 * clk_src=3); the reference mainline comments call for 192 MHz, but
 * msdcpll_d8 (192 MHz) is not one of the msdc30_1_sel parents in this clock
 * driver.  The original parent is restored on unload, so the module can be
 * removed as a rollback (the rc line can also simply be dropped).
 *
 * Load it before nikel_sd_gpio (which retriggers the msdc1 probe and makes
 * mtk-sd sample src_clk_freq), or unbind msdc1, load, then bind.
 */

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>

#include <dt-bindings/clock/mt6797-clk.h>

static int clk_id = CLK_TOP_SYSPLL2_D2;
module_param(clk_id, int, 0444);
MODULE_PARM_DESC(clk_id, "topckgen clock id for the msdc30_1 source parent (default syspll2_d2 = 182 MHz)");

static struct clk *nk_hclk;
static struct clk *nk_src;
static struct clk *nk_orig_parent;

static int __init nk_sd_clk_init(void)
{
	struct of_phandle_args spec = { };
	struct device_node *np, *top;
	struct clk *parent;
	unsigned long before, after;
	int ret;

	np = of_find_node_by_path("/mtk-msdc.0/msdc1@11240000");
	if (!np)
		np = of_find_node_by_path("/soc/mtk-msdc.0/msdc1@11240000");
	if (!np) {
		pr_err("nikel-sd-clk: msdc1 node not found\n");
		return -ENODEV;
	}

	nk_hclk = of_clk_get(np, 0);
	of_node_put(np);
	if (IS_ERR(nk_hclk)) {
		pr_err("nikel-sd-clk: hclk lookup failed (%ld)\n",
		       PTR_ERR(nk_hclk));
		nk_hclk = NULL;
		return -ENODEV;
	}

	nk_src = clk_get_parent(nk_hclk);
	if (!nk_src) {
		clk_put(nk_hclk);
		nk_hclk = NULL;
		return -ENODEV;
	}

	nk_orig_parent = clk_get_parent(nk_src);
	before = clk_get_rate(nk_src);

	top = of_find_compatible_node(NULL, NULL, "mediatek,mt6797-topckgen");
	if (!top) {
		clk_put(nk_hclk);
		nk_hclk = NULL;
		return -ENODEV;
	}
	spec.np = top;
	spec.args_count = 1;
	spec.args[0] = clk_id;

	parent = of_clk_get_from_provider(&spec);
	of_node_put(top);

	ret = -EINVAL;
	if (!IS_ERR(parent)) {
		ret = clk_set_parent(nk_src, parent);
		clk_put(parent);
	}
	if (ret)
		ret = clk_set_rate(nk_src, 192000000);

	after = clk_get_rate(nk_src);
	pr_info("nikel-sd-clk: msdc1 source %lu -> %lu Hz (clk_id %d, ret %d)\n",
		before, after, clk_id, ret);
	return 0;
}

static void __exit nk_sd_clk_exit(void)
{
	if (nk_src && nk_orig_parent) {
		if (clk_set_parent(nk_src, nk_orig_parent))
			pr_warn("nikel-sd-clk: could not restore original parent\n");
	}
	if (nk_hclk)
		clk_put(nk_hclk);
}

module_init(nk_sd_clk_init);
module_exit(nk_sd_clk_exit);

MODULE_DESCRIPTION("Optional MSDC1 182 MHz source for nikel SD");
MODULE_LICENSE("GPL");
MODULE_AUTHOR("nikel GKI port");
