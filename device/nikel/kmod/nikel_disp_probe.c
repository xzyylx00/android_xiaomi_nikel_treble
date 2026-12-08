// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_disp_probe - read-only RDMA0/DSI0/MMSYS register snapshot.
 *
 * Runtime userspace /dev/mem access to the display blocks wedges this SoC
 * (both DSI and RDMA).  This module does the same reads in kernel context
 * with ioremap/readl, which is how the vendor display driver accesses them.
 * It never writes a register and never enables an interrupt.
 *
 * It takes a sample 15 s after load and another 30 s later, so a module
 * loaded by the first stage produces a snapshot after Android/SF are up.
 *
 * The first-stage init masks RDMA/DSI interrupts and starts RDMA0 -> DSI0;
 * the snapshot therefore also confirms INT_ENABLE stays 0.
 */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/workqueue.h>

#define RDMA_PA		0x1400f000UL
#define DSI_PA		0x1401c000UL
#define MMSYS_PA	0x14000000UL
#define MIPITX_PA	0x10215000UL

static void __iomem *rdma;
static void __iomem *dsi;
static void __iomem *mmsys;
static void __iomem *mipitx;
static struct delayed_work probe_work;
static int sample;

static u32 r32(void __iomem *base, u32 off)
{
	return readl(base + off);
}

static void log_clock(const char *name)
{
	struct clk *c = clk_get(NULL, name);

	if (IS_ERR(c)) {
		pr_info("nikel-disp-probe: clk %s not found (%ld)\n", name,
			PTR_ERR(c));
		return;
	}
	pr_info("nikel-disp-probe: clk %s = %lu Hz\n", name,
		(unsigned long)clk_get_rate(c));
	clk_put(c);
}

static void probe_sample(struct work_struct *w)
{
	u32 con = 0, intsta = 0, out1 = 0, out2 = 0, in1 = 0, in2 = 0;
	u32 cg0, cg1;
	int rdma_on, dsi_on;

	if (!rdma || !dsi || !mmsys || !mipitx)
		return;

	/* Read the MMSYS clock gates first.  If a block's gate is off, do
	 * not touch its register window: an unclocked peripheral access can
	 * hang the SoC, which is what the userspace /dev/mem reads did. */
	cg0 = r32(mmsys, 0x100);
	cg1 = r32(mmsys, 0x110);
	pr_info("nikel-disp-probe[%d]: MMSYS dsi0_sel=%u rdma0_sout=%u "
		"ovl0_sout=%u cg0=%08x cg1=%08x (rdma0_gate=%u "
		"dsi0_mm_gate=%u dsi0_if_gate=%u smi_gate=%u)\n",
		sample, r32(mmsys, 0x07c) & 0xf, r32(mmsys, 0x090) & 0xf,
		r32(mmsys, 0x098) & 0xf, cg0, cg1,
		(cg0 >> 19) & 1, cg1 & 1, (cg1 >> 1) & 1, cg0 & 1);

	if (cg0 == 0xffffffffu || cg1 == 0xffffffffu) {
		pr_err("nikel-disp-probe[%d]: MMSYS read invalid; skip\n",
		       sample);
		goto next;
	}

	rdma_on = !((cg0 >> 19) & 1);
	dsi_on = !(cg1 & 0x3);

	if (rdma_on) {
		con = r32(rdma, 0x010);
		intsta = r32(rdma, 0x004);
		out1 = r32(rdma, 0x0fc);
		in1 = r32(rdma, 0x0f0);
		msleep(1000);
		out2 = r32(rdma, 0x0fc);
		in2 = r32(rdma, 0x0f0);
		pr_info("nikel-disp-probe[%d]: RDMA con=%08x inten=%08x "
			"intsta=%08x size=%ux%u memcon=%08x pitch=%u "
			"addr=%08x\n",
			sample, con, r32(rdma, 0x000), intsta,
			r32(rdma, 0x014) & 0xfff,
			r32(rdma, 0x018) & 0xfffff, r32(rdma, 0x024),
			r32(rdma, 0x02c), r32(rdma, 0xf00));
		pr_info("nikel-disp-probe[%d]: RDMA gmc0=%08x gmc1=%08x "
			"gmc2=%08x fifo=%08x slow=%08x sodi=%08x dvfs=%08x "
			"sram=%08x bg0=%08x bg1=%08x\n",
			sample, r32(rdma, 0x030), r32(rdma, 0x034),
			r32(rdma, 0x03c), r32(rdma, 0x040), r32(rdma, 0x038),
			r32(rdma, 0x0a8), r32(rdma, 0x0ac), r32(rdma, 0x0b0),
			r32(rdma, 0x0a0), r32(rdma, 0x0a4));
		pr_info("nikel-disp-probe[%d]: RDMA counters in_p=%u->%u "
			"out_line=%u->%u %s\n", sample, in1, in2, out1, out2,
			(out1 == out2 && in1 == in2 && (con & 1)) ?
			"STALLED" : "advancing");
	} else {
		pr_info("nikel-disp-probe[%d]: rdma0 clock gated; RDMA "
			"registers not read\n", sample);
	}

	if (dsi_on) {
		pr_info("nikel-disp-probe[%d]: DSI start=%08x status=%08x "
			"intsta=%08x mode=%08x txrx=%08x ps=%08x vact=%u "
			"hsa=%u hbp=%u hfp=%u lccon=%08x ld0con=%08x\n",
			sample, r32(dsi, 0x000), r32(dsi, 0x004),
			r32(dsi, 0x00c), r32(dsi, 0x014), r32(dsi, 0x018),
			r32(dsi, 0x01c), r32(dsi, 0x02c) & 0x7fff,
			r32(dsi, 0x050), r32(dsi, 0x054), r32(dsi, 0x058),
			r32(dsi, 0x104), r32(dsi, 0x108));
		pr_info("nikel-disp-probe[%d]: DSI phy 110=%08x 114=%08x "
			"118=%08x 11c=%08x MIPITX 00=%08x 04=%08x 08=%08x\n",
			sample, r32(dsi, 0x110), r32(dsi, 0x114),
			r32(dsi, 0x118), r32(dsi, 0x11c),
			r32(mipitx, 0x000), r32(mipitx, 0x004),
			r32(mipitx, 0x008));
	} else {
		pr_info("nikel-disp-probe[%d]: dsi0 clock gated; DSI/MIPI "
			"registers not read\n", sample);
	}

next:
	if (sample == 0)
		log_clock("mm_sel");
	sample++;
	if (sample < 3)
		schedule_delayed_work(&probe_work, 30 * HZ);
}

static int __init nikel_disp_probe_init(void)
{
	rdma = ioremap(RDMA_PA, 0x1000);
	dsi = ioremap(DSI_PA, 0x1000);
	mmsys = ioremap(MMSYS_PA, 0x1000);
	mipitx = ioremap(MIPITX_PA, 0x1000);
	if (!rdma || !dsi || !mmsys || !mipitx) {
		pr_err("nikel-disp-probe: ioremap failed\n");
		return -ENOMEM;
	}
	INIT_DELAYED_WORK(&probe_work, probe_sample);
	schedule_delayed_work(&probe_work, 15 * HZ);
	pr_info("nikel-disp-probe: loaded; samples at ~15s and ~45s\n");
	return 0;
}

static void __exit nikel_disp_probe_exit(void)
{
	cancel_delayed_work_sync(&probe_work);
	if (rdma)
		iounmap(rdma);
	if (dsi)
		iounmap(dsi);
	if (mmsys)
		iounmap(mmsys);
	if (mipitx)
		iounmap(mipitx);
}

module_init(nikel_disp_probe_init);
module_exit(nikel_disp_probe_exit);

MODULE_DESCRIPTION("Read-only MT6797 RDMA0/DSI0/MMSYS register probe");
MODULE_LICENSE("GPL");
