// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2026 Gemini PDA Mainline Project */

#include <linux/clk-provider.h>
#include <linux/platform_device.h>
#include <dt-bindings/clock/mt6797-clk.h>

#include "clk-gate.h"
#include "clk-mtk.h"

static const struct mtk_gate_regs mfg_cg_regs = {
	.set_ofs = 0x0004,
	.clr_ofs = 0x0008,
	.sta_ofs = 0x0000,
};

static const struct mtk_gate mfg_clks[] = {
	GATE_MTK(CLK_MFG_BG3D, "mfg_bg3d", "mfg_sel", &mfg_cg_regs, 0,
		 &mtk_clk_gate_ops_setclr),
};

static int clk_mt6797_mfg_probe(struct platform_device *pdev)
{
	struct device_node *node = pdev->dev.of_node;
	struct clk_hw_onecell_data *clk_data;
	int ret;

	clk_data = mtk_alloc_clk_data(CLK_MFG_NR);
	if (!clk_data)
		return -ENOMEM;

	ret = mtk_clk_register_gates(&pdev->dev, node, mfg_clks,
				     ARRAY_SIZE(mfg_clks), clk_data);
	if (ret)
		goto err_free;

	ret = of_clk_add_hw_provider(node, of_clk_hw_onecell_get, clk_data);
	if (ret)
		goto err_unregister;

	platform_set_drvdata(pdev, clk_data);
	return 0;

err_unregister:
	mtk_clk_unregister_gates(mfg_clks, ARRAY_SIZE(mfg_clks), clk_data);
err_free:
	mtk_free_clk_data(clk_data);
	return ret;
}

static int clk_mt6797_mfg_remove(struct platform_device *pdev)
{
	struct clk_hw_onecell_data *clk_data = platform_get_drvdata(pdev);

	of_clk_del_provider(pdev->dev.of_node);
	mtk_clk_unregister_gates(mfg_clks, ARRAY_SIZE(mfg_clks), clk_data);
	mtk_free_clk_data(clk_data);
	return 0;
}

static const struct of_device_id of_match_clk_mt6797_mfg[] = {
	{ .compatible = "mediatek,mt6797-mfgsys" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6797_mfg);

static struct platform_driver clk_mt6797_mfg_drv = {
	.probe = clk_mt6797_mfg_probe,
	.remove = clk_mt6797_mfg_remove,
	.driver = {
		.name = "clk-mt6797-mfg",
		.of_match_table = of_match_clk_mt6797_mfg,
	},
};
module_platform_driver(clk_mt6797_mfg_drv);

MODULE_DESCRIPTION("MediaTek MT6797 MFGSYS clock driver");
MODULE_LICENSE("GPL");
