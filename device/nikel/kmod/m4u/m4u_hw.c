/*
 * Copyright (C) 2015 MediaTek Inc.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 */

#include <linux/slab.h>
#include <linux/interrupt.h>
#include <linux/clk.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/sched/clock.h>
#include <linux/of.h>
#include <linux/of_address.h>

#include "m4u_priv.h"
#include "m4u_platform.h"
#include "m4u_hw.h"

static m4u_domain_t gM4uDomain;

static unsigned long gM4UBaseAddr[TOTAL_M4U_NUM];
static unsigned long gLarbBaseAddr[SMI_LARB_NR];
static unsigned long gPericfgBaseAddr;
static unsigned int gM4UTagCount[] = { 64 };

/*
 * 6.6 port: the live MT6797 DT routes every m4u clock through
 * mmsys_config@14000000, vdec_gcon, venc_gcon, camsys_config, imgsys_config,
 * mjc_config and scpsys.  None of those nodes has a CCF provider in this
 * kernel (CONFIG_COMMON_CLK_MT6797_{MMSYS,VDECSYS,VENCSYS,IMGSYS} and
 * CONFIG_MTK_SCPSYS are all off), and the VDEC/VENC/ISP/MJC power domains are
 * not registered.  Touching an SMI LARB whose clock or MTCMOS domain is off
 * hangs the interconnect, so only LARBs in this mask are ever accessed.
 *
 * M4U_CODEC_ONLY build (nikel_m4u_codec.ko): only LARB1 (VDEC) and LARB3
 * (VENC) are ever allowed, and only after their CCF clocks resolve AND the
 * SPM power-status bits say the domain is on.  LARB0/LARB5 (display) are
 * hard-denied regardless of the mask.
 */
#ifndef M4U_CODEC_ONLY
#define M4U_CODEC_ONLY 1
#endif

#if M4U_CODEC_ONLY
#define M4U_DEFAULT_LARB_MASK 0x0A	/* bit1 VDEC | bit3 VENC */
#else
#define M4U_DEFAULT_LARB_MASK 0x21	/* bit0 larb0 | bit5 larb5 */
#endif

unsigned int gM4uLarbMask = M4U_DEFAULT_LARB_MASK;
module_param_named(larb_mask, gM4uLarbMask, uint, 0644);
MODULE_PARM_DESC(larb_mask,
	"bitmap of SMI LARBs to allow (codec build default 0x0A = larb1|larb3)");

/*
 * Legacy display/MDP bring-up from the 3.18 driver (infracfg 0x70C bit9 and
 * MDP port MMU_EN).  Off by default: the codec-only build must not touch the
 * display domain.  Explicitly opt in only on a display-safe test image.
 */
static bool m4u_legacy_display_init;
module_param_named(legacy_display_init, m4u_legacy_display_init, bool, 0644);
MODULE_PARM_DESC(legacy_display_init,
	"enable 3.18 display/MDP init (infracfg 0x70C, MDP MMU_EN); default 0");

/*
 * The live DT describes the M4U interrupt as type 8.  Under the mainline
 * irq.h encoding that is IRQ_TYPE_LEVEL_LOW, which a GIC SPI cannot
 * represent; forcing LEVEL_HIGH leaves the (active-low) line permanently
 * asserted and produces an un-clearable interrupt storm (observed on p21:
 * ISR status 0x0, repeated thousands of times, display blanked).  Fault
 * reporting is therefore opt-in and defaults to off; normal alloc/map/unmap
 * does not need the IRQ.
 */
static bool m4u_irq_enable;
module_param_named(irq_enable, m4u_irq_enable, bool, 0644);
MODULE_PARM_DESC(irq_enable,
	"request the M4U fault IRQ (default 0; DT type 8/level-low is not GIC-representable)");
static bool gM4uIrqRequested;

/* mmsys_config@14000000 clock gate registers (set-ofs 0x104, clr 0x108) */
#define MMSYS_CG_STA		0x0100
#define MMSYS_CG_SET		0x0104
#define MMSYS_CG_CLR		0x0108
#define MMSYS_GATE_SMI_COMMON	BIT(0)
#define MMSYS_GATE_SMI_LARB0	BIT(1)
#define MMSYS_GATE_SMI_LARB5	BIT(2)

static void __iomem *gMmsysBase;

/*
 * Read-only VDEC/VENC power check.  After the p21 DTS the MT6797 scpsys node
 * is <0x10006000 0x1000> (SPM) and the mainline mtk-scpsys driver reports
 * VDEC on PWR_STATUS bit 7 and VENC on bit 21.  We only ever read the status
 * registers; we never drive SPM or the power sequence.
 *
 * On the old hybrid DT the scpsys node's first reg is infracfg
 * (0x10001000), so the status read would be meaningless.  Detect that and
 * refuse all LARB access instead of guessing.
 */
#define M4U_SPM_PWR_STATUS	0x180
#define M4U_SPM_PWR_STATUS_2ND	0x184
#define M4U_SPM_VDEC_BIT	7
#define M4U_SPM_VENC_BIT	21

static void __iomem *gM4uSpmBase;
static bool gM4uSpmValid;
static bool gM4uLarbInited[SMI_LARB_NR];
static bool gM4uLarbClockOn[SMI_LARB_NR];

static void m4u_spm_init(void)
{
	struct device_node *np;
	struct resource res;

	np = of_find_compatible_node(NULL, NULL, "mediatek,mt6797-scpsys");
	if (!np) {
		M4UMSG("scpsys node missing: VDEC/VENC power check unavailable\n");
		return;
	}
	if (of_address_to_resource(np, 0, &res)) {
		M4UMSG("scpsys reg0 unreadable: VDEC/VENC power check unavailable\n");
		return;
	}
	if (res.start != 0x10006000) {
		M4UMSG("scpsys reg0=0x%llx is not SPM: power check disabled (old DT?)\n",
		       (unsigned long long)res.start);
		return;
	}
	gM4uSpmBase = of_iomap(np, 0);
	if (!gM4uSpmBase) {
		M4UMSG("SPM ioremap failed: VDEC/VENC power check unavailable\n");
		return;
	}
	gM4uSpmValid = true;
	M4UMSG("SPM power check ready: status=0x%x/0x%x\n",
	       readl(gM4uSpmBase + M4U_SPM_PWR_STATUS),
	       readl(gM4uSpmBase + M4U_SPM_PWR_STATUS_2ND));
}

static bool m4u_domain_on(int larb)
{
	u32 bit, s, s2;

	if (!gM4uSpmValid)
		return false;

	switch (larb) {
	case 1:
		bit = BIT(M4U_SPM_VDEC_BIT);
		break;
	case 3:
		bit = BIT(M4U_SPM_VENC_BIT);
		break;
	default:
		return false;
	}

	s = readl(gM4uSpmBase + M4U_SPM_PWR_STATUS);
	s2 = readl(gM4uSpmBase + M4U_SPM_PWR_STATUS_2ND);
	return (s & bit) && (s2 & bit);
}

/* Are the CCF clocks needed to touch this LARB's registers present? */
static bool m4u_larb_clock_available(int larb)
{
	if (!gM4uDev)
		return false;

	switch (larb) {
	case 1:
		return gM4uDev->smi_clk[VDEC_CKEN] &&
		       gM4uDev->smi_clk[VDEC_LARB1_CKEN];
	case 3:
		return gM4uDev->smi_clk[VENC_1] != NULL;
	default:
		return false;
	}
}

static M4U_RANGE_DES_T gM4u0_seq[M4U0_SEQ_NR * 2] = { {0} };

/* static M4U_RANGE_DES_T gM4u1_seq[M4U1_SEQ_NR] = {{0}}; */
static M4U_RANGE_DES_T *gM4USeq[] = { gM4u0_seq, NULL };
static M4U_MAU_STATUS_T gM4u0_mau[M4U0_MAU_NR] = { {0} };

static unsigned int gMAU_candidate_id = M4U0_MAU_NR - 1;

static DEFINE_MUTEX(gM4u_seq_mutex);

static M4U_PROG_DIST_T gM4U0_prog_pfh[M4U0_PROG_PFH_NR * 2] = { {0} };

/* static M4U_PROG_DIST_T gM4u1_prog_pfh[M4U0_PROG_PFH_NR] = {{0}}; */
static M4U_PROG_DIST_T *gM4UProgPfh[] = { gM4U0_prog_pfh, NULL };

static DEFINE_MUTEX(gM4u_prog_pfh_mutex);

#define TF_PROTECT_BUFFER_SIZE 128L

int gM4U_L2_enable = 1;
int gM4U_4G_DRAM_Mode = 0;


static spinlock_t gM4u_reg_lock;
int gM4u_port_num = M4U_PORT_UNKNOWN;

static DEFINE_MUTEX(m4u_larb0_mutex);

int m4u_invalid_tlb(int m4u_id, int L2_en, int isInvAll, unsigned int mva_start, unsigned int mva_end)
{
	unsigned int reg = 0;
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];

	if (mva_start >= mva_end)
		isInvAll = 1;

	if (!isInvAll) {
		mva_start = round_down(mva_start, SZ_4K);
		mva_end = round_up(mva_end, SZ_4K);
	}

	if (L2_en)
		reg = F_MMU_INV_EN_L2;

	reg |= F_MMU_INV_EN_L1;

	M4U_WriteReg32(m4u_base, REG_INVLID_SEL, reg);

	if (isInvAll)
		M4U_WriteReg32(m4u_base, REG_MMU_INVLD, F_MMU_INV_ALL);
	else {
		/*
		   unsigned int type_start = m4u_get_pt_type(gPgd_nonsec, mva_start);
		   unsigned int type_end = m4u_get_pt_type(gPgd_nonsec, mva_end);
		   unsigned int type = max(type_start, type_end);
		   unsigned int alignment;
		   if(type > MMU_PT_TYPE_SUPERSECTION)
		   type = MMU_PT_TYPE_SUPERSECTION;
		   alignment = m4u_get_pt_type_size(type) - 1;

		   M4U_WriteReg32(m4u_base, REG_MMU_INVLD_SA ,mva_start & (~alignment));
		   M4U_WriteReg32(m4u_base, REG_MMU_INVLD_EA, mva_end | alignment);
		   M4U_WriteReg32(m4u_base, REG_MMU_INVLD, F_MMU_INV_RANGE);
		 */

		M4U_WriteReg32(m4u_base, REG_MMU_INVLD_SA, mva_start);
		M4U_WriteReg32(m4u_base, REG_MMU_INVLD_EA, mva_end);
		M4U_WriteReg32(m4u_base, REG_MMU_INVLD, F_MMU_INV_RANGE);
	}

	if (!isInvAll) {
		int timeout = 100000;

		while (!M4U_ReadReg32(m4u_base, REG_MMU_CPE_DONE) && --timeout)
			cpu_relax();
		if (!timeout)
			M4UMSG("warning: M4U CPE_DONE timeout (mva 0x%x-0x%x)\n",
			       mva_start, mva_end);
		M4U_WriteReg32(m4u_base, REG_MMU_CPE_DONE, 0);
	}

	return 0;
}

static void m4u_invalid_tlb_all(int m4u_id)
{
	m4u_invalid_tlb(m4u_id, gM4U_L2_enable, 1, 0, 0);
}

void m4u_invalid_tlb_by_range(m4u_domain_t *m4u_domain, unsigned int mva_start,
			      unsigned int mva_end)
{
	int i;

	/* to-do: should get m4u connected to domain here */
	for (i = 0; i < TOTAL_M4U_NUM; i++)
		m4u_invalid_tlb(i, gM4U_L2_enable, 0, mva_start, mva_end);
	/* m4u_invalid_tlb_all(0); */
	/* m4u_invalid_tlb_all(1); */
}

static int __m4u_dump_rs_info(unsigned int va[], unsigned int pa[], unsigned int st[], unsigned int pte[])
{
	int i;

	M4ULOG_MID("m4u dump RS information =====>\n");
	M4ULOG_MID("id mva        valid   port-id       pa         pte     larb  w/r  other-status\n");
	for (i = 0; i < MMU_TOTAL_RS_NR; i++) {
		M4ULOG_MID("%d: 0x%8x %5d   0x%3x    0x%8x   0x%8x %d     %d  0x%3x\n", i,
			   F_MMU_RSx_VA_GET(va[i]), F_MMU_RSx_VA_VALID(va[i]),
			   F_MMU_RSx_VA_PID(va[i]), pa[i], pte[i], F_MMU_RSx_ST_LID(st[i]),
			   F_MMU_RSx_ST_WRT(st[i]), F_MMU_RSx_ST_OTHER(st[i]));
	}
	M4ULOG_MID("m4u dump RS information done =====>\n");
	return 0;
}

static int m4u_dump_rs_info(int m4u_index, int m4u_slave_id)
{
	unsigned long m4u_base = gM4UBaseAddr[m4u_index];
	int i;
	unsigned int va[MMU_TOTAL_RS_NR], pa[MMU_TOTAL_RS_NR], st[MMU_TOTAL_RS_NR], pte[MMU_TOTAL_RS_NR];

	for (i = 0; i < MMU_TOTAL_RS_NR; i++) {
		va[i] = COM_ReadReg32((m4u_base + REG_MMU_RSx_VA(m4u_slave_id, i)));
		pa[i] = COM_ReadReg32((m4u_base + REG_MMU_RSx_PA(m4u_slave_id, i)));
		st[i] = COM_ReadReg32((m4u_base + REG_MMU_RSx_ST(m4u_slave_id, i)));
		pte[i] = COM_ReadReg32((m4u_base + REG_MMU_RSx_2ND_BASE(m4u_slave_id, i)));
	}

	M4ULOG_MID("m4u dump RS information index: %d=====>\n", m4u_slave_id);
	__m4u_dump_rs_info(va, pa, st, pte);
	M4ULOG_MID("m4u dump RS information done =====>\n");
	return 0;
}

static inline void m4u_clear_intr(unsigned int m4u_id)
{
	m4uHw_set_field_by_mask(gM4UBaseAddr[m4u_id], REG_MMU_INT_L2_CONTROL, F_INT_L2_CLR_BIT,
				F_INT_L2_CLR_BIT);
}

static inline void m4u_enable_intr(unsigned int m4u_id)
{
	M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_INT_L2_CONTROL, 0x6f);
	M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_INT_MAIN_CONTROL, 0xffffffff);
}

static inline void m4u_disable_intr(unsigned int m4u_id)
{
	M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_INT_L2_CONTROL, 0);
	M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_INT_MAIN_CONTROL, 0);
}

static inline void m4u_intr_modify_all(unsigned long enable)
{
	int i;

	for (i = 0; i < TOTAL_M4U_NUM; i++) {
		if (enable)
			m4u_enable_intr(i);
		else
			m4u_disable_intr(i);
	}
}

struct mau_config_info {
	int m4u_id;
	int m4u_slave_id;
	int mau_set;
	unsigned int start;
	unsigned int end;
	unsigned int port_mask;
	unsigned int larb_mask;
	unsigned int write_monitor;     /* :1; */
	unsigned int virt;      /* :1; */
	unsigned int io;	/* :1; */
	unsigned int start_bit32;       /* :1; */
	unsigned int end_bit32; /* :1; */
};

int mau_start_monitor(int m4u_id, int m4u_slave_id, int mau_set,
		      int wr, int vir, int io, int bit32,
		      unsigned int start, unsigned int end, unsigned int port_mask, unsigned int larb_mask)
{
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];

	if (0 == m4u_base)
		return -1;

	M4ULOG_HIGH("mau_start_monitor [%d], start=0x%x, end=0x%x, write: %d, port_mask=0x%x, larb_mask=0x%x\n",
	 mau_set, start, end, wr, port_mask, larb_mask);

	M4U_WriteReg32(m4u_base, REG_MMU_MAU_START(m4u_slave_id, mau_set), start);
	M4U_WriteReg32(m4u_base, REG_MMU_MAU_START_BIT32(m4u_slave_id, mau_set), !!(bit32));
	M4U_WriteReg32(m4u_base, REG_MMU_MAU_END(m4u_slave_id, mau_set), end);
	M4U_WriteReg32(m4u_base, REG_MMU_MAU_END_BIT32(m4u_slave_id, mau_set), !!(bit32));

	M4U_WriteReg32(m4u_base, REG_MMU_MAU_PORT_EN(m4u_slave_id, mau_set), port_mask);

	m4uHw_set_field_by_mask(m4u_base, REG_MMU_MAU_LARB_EN(m4u_slave_id),
				F_MAU_LARB_MSK(mau_set), F_MAU_LARB_VAL(mau_set, larb_mask));

	m4uHw_set_field_by_mask(m4u_base, REG_MMU_MAU_IO(m4u_slave_id),
				F_MAU_BIT_VAL(1, mau_set), F_MAU_BIT_VAL(io, mau_set));

	m4uHw_set_field_by_mask(m4u_base, REG_MMU_MAU_RW(m4u_slave_id),
				F_MAU_BIT_VAL(1, mau_set), F_MAU_BIT_VAL(wr, mau_set));

	m4uHw_set_field_by_mask(m4u_base, REG_MMU_MAU_VA(m4u_slave_id),
				F_MAU_BIT_VAL(1, mau_set), F_MAU_BIT_VAL(vir, mau_set));

	return 0;
}

int config_mau(M4U_MAU_STRUCT mau)
{
	int i;
	int free_id = -1;
	int m4u_id = m4u_port_2_m4u_id(mau.port);
	int larb = m4u_port_2_larb_id(mau.port);
	unsigned int MVAStart = mau.mva;
	unsigned int MVAEnd = mau.mva + mau.size;

	if (0 != m4u_id)
		return -1;

	for (i = 0; i < M4U0_MAU_NR; i++) {
		if (0 != gM4u0_mau[i].Enabled) {
			if (MVAStart >= gM4u0_mau[i].MVAStart && MVAEnd <= gM4u0_mau[i].MVAEnd) {       /* no overlap */
				if (mau.enable == 0) {
					gM4u0_mau[i].Enabled = 0;
					mau_start_monitor(0, 0, i, 0, 0, 0, 0, 0, 0, 0, 0);
					continue;
				}
			}
		} else
			free_id = i;
	}

	if (mau.enable == 0)
		return 0;

	if (free_id == -1) {
		if (mau.force == 0)
			return -1;

		free_id = gMAU_candidate_id;
		if (0 == gMAU_candidate_id)
			gMAU_candidate_id = M4U0_MAU_NR - 1;
		else
			gMAU_candidate_id--;

	}

	gM4u0_mau[free_id].Enabled = 1;
	gM4u0_mau[free_id].MVAStart = MVAStart;
	gM4u0_mau[free_id].MVAEnd = MVAEnd;
	gM4u0_mau[free_id].port = mau.port;

	mau_start_monitor(m4u_id, larb_2_m4u_slave_id(larb), free_id, (int)mau.write,
			1, 0, 0, MVAStart, MVAEnd, 1 << m4u_port_2_larb_port(mau.port), 1 << larb);
	return free_id;
}

/* notes: you must fill cfg->m4u_id/m4u_slave_id/mau_set before call this func. */
int mau_get_config_info(struct mau_config_info *cfg)
{
	int m4u_id = cfg->m4u_id;
	int m4u_slave_id = cfg->m4u_slave_id;
	int mau_set = cfg->mau_set;
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];

	cfg->start = M4U_ReadReg32(m4u_base, REG_MMU_MAU_START(m4u_slave_id, mau_set));
	cfg->end = M4U_ReadReg32(m4u_base, REG_MMU_MAU_END(m4u_slave_id, mau_set));
	cfg->start_bit32 = M4U_ReadReg32(m4u_base, REG_MMU_MAU_START_BIT32(m4u_slave_id, mau_set));
	cfg->end_bit32 = M4U_ReadReg32(m4u_base, REG_MMU_MAU_START_BIT32(m4u_slave_id, mau_set));
	cfg->port_mask = M4U_ReadReg32(m4u_base, REG_MMU_MAU_PORT_EN(m4u_slave_id, mau_set));
	cfg->larb_mask =
		m4uHw_get_field_by_mask(m4u_base, REG_MMU_MAU_LARB_EN(m4u_slave_id),
					F_MAU_LARB_MSK(mau_set));

	cfg->io =
		!!(m4uHw_get_field_by_mask
		   (m4u_base, REG_MMU_MAU_IO(m4u_slave_id), F_MAU_BIT_VAL(1, mau_set)));

	cfg->write_monitor =
		!!m4uHw_get_field_by_mask(m4u_base, REG_MMU_MAU_RW(m4u_slave_id),
					  F_MAU_BIT_VAL(1, mau_set));

	cfg->virt =
		!!m4uHw_get_field_by_mask(m4u_base, REG_MMU_MAU_VA(m4u_slave_id),
					  F_MAU_BIT_VAL(1, mau_set));

	return 0;
}

int __mau_dump_status(int m4u_id, int m4u_slave_id, int mau)
{
	unsigned long m4u_base;
	unsigned int status;
	unsigned int assert_id, assert_addr, assert_b32;
	int larb, port;
	struct mau_config_info mau_cfg;

	m4u_base = gM4UBaseAddr[m4u_id];
	status = M4U_ReadReg32(m4u_base, REG_MMU_MAU_ASSERT_ST(m4u_slave_id));

	if (status & (1 << mau)) {
		M4ULOG_HIGH("mau_assert in set %d\n", mau);
		assert_id = M4U_ReadReg32(m4u_base, REG_MMU_MAU_ASSERT_ID(m4u_slave_id, mau));
		assert_addr = M4U_ReadReg32(m4u_base, REG_MMU_MAU_ADDR(m4u_slave_id, mau));
		assert_b32 = M4U_ReadReg32(m4u_base, REG_MMU_MAU_ADDR_BIT32(m4u_slave_id, mau));
		larb = F_MMU_MAU_ASSERT_ID_LARB(assert_id);
		port = F_MMU_MAU_ASSERT_ID_PORT(assert_id);
		M4ULOG_HIGH("id=0x%x(%s),addr=0x%x,b32=0x%x\n", assert_id,
				m4u_get_port_name(larb_port_2_m4u_port(larb, port)), assert_addr, assert_b32);

		M4U_WriteReg32(m4u_base, REG_MMU_MAU_CLR(m4u_slave_id), (1 << mau));
		M4U_WriteReg32(m4u_base, REG_MMU_MAU_CLR(m4u_slave_id), 0);

		mau_cfg.m4u_id = m4u_id;
		mau_cfg.m4u_slave_id = m4u_slave_id;
		mau_cfg.mau_set = mau;
		mau_get_config_info(&mau_cfg);
		M4ULOG_HIGH
		("mau_cfg: start=0x%x,end=0x%x,virt(%d),io(%d),wr(%d),s_b32(%d),e_b32(%d)\n",
		 mau_cfg.start, mau_cfg.end, mau_cfg.virt, mau_cfg.io, mau_cfg.write_monitor,
		 mau_cfg.start_bit32, mau_cfg.end_bit32);

	} else
		M4ULOG_MID("mau no assert in set %d\n", mau);

	return 0;
}

int mau_dump_status(int m4u_id, int m4u_slave_id)
{
	int i;

	for (i = 0; i < MAU_NR_PER_M4U_SLAVE; i++)
		__mau_dump_status(m4u_id, m4u_slave_id, i);

	return 0;
}

int m4u_dump_reg(int m4u_index, unsigned int start)
{
	int i;

	M4UINFO("Register Start =======\n");
	for (i = 0; i < 368 / 8; i += 4) {
		M4UINFO("+0x%x, 0x%x, 0x%x, 0x%x, 0x%x, 0x%x, 0x%x, 0x%x, 0x%x\n", start + 8 * i,
			M4U_ReadReg32(gM4UBaseAddr[m4u_index], start + 8 * i + 4 * 0),
			M4U_ReadReg32(gM4UBaseAddr[m4u_index], start + 8 * i + 4 * 1),
			M4U_ReadReg32(gM4UBaseAddr[m4u_index], start + 8 * i + 4 * 2),
			M4U_ReadReg32(gM4UBaseAddr[m4u_index], start + 8 * i + 4 * 3),
			M4U_ReadReg32(gM4UBaseAddr[m4u_index], start + 8 * i + 4 * 4),
			M4U_ReadReg32(gM4UBaseAddr[m4u_index], start + 8 * i + 4 * 5),
			M4U_ReadReg32(gM4UBaseAddr[m4u_index], start + 8 * i + 4 * 6),
			M4U_ReadReg32(gM4UBaseAddr[m4u_index], start + 8 * i + 4 * 7));
	}
	M4UINFO("Register End ==========\n");

	return 0;
}

unsigned int m4u_get_main_descriptor(int m4u_id, int m4u_slave_id, int idx)
{
	unsigned int regValue = 0;
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];

	regValue = F_READ_ENTRY_EN
		   | F_READ_ENTRY_MMx_MAIN(m4u_slave_id)
		   | F_READ_ENTRY_MAIN_IDX(idx);

	M4U_WriteReg32(m4u_base, REG_MMU_READ_ENTRY, regValue);
	while (M4U_ReadReg32(m4u_base, REG_MMU_READ_ENTRY) & F_READ_ENTRY_EN)
		;
	return M4U_ReadReg32(m4u_base, REG_MMU_DES_RDATA);
}

unsigned int m4u_get_main_tag(int m4u_id, int m4u_slave_id, int idx)
{
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];

	return M4U_ReadReg32(m4u_base, REG_MMU_MAIN_TAG(m4u_slave_id, idx));
}

void m4u_get_main_tlb(int m4u_id, int m4u_slave_id, int idx, mmu_tlb_t *pTlb)
{
	pTlb->tag = m4u_get_main_tag(m4u_id, m4u_slave_id, idx);
	pTlb->desc = m4u_get_main_descriptor(m4u_id, m4u_slave_id, idx);
}

unsigned int m4u_get_pfh_tlb(int m4u_id, int set, int page, int way, mmu_tlb_t *pTlb)
{
	unsigned int regValue = 0;
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];

	regValue = F_READ_ENTRY_EN
		   | F_READ_ENTRY_PFH
		   | F_READ_ENTRY_PFH_IDX(set)
		   | F_READ_ENTRY_PFH_PAGE_IDX(page)
		   | F_READ_ENTRY_PFH_WAY(way);

	M4U_WriteReg32(m4u_base, REG_MMU_READ_ENTRY, regValue);
	while (M4U_ReadReg32(m4u_base, REG_MMU_READ_ENTRY) & F_READ_ENTRY_EN)
		;
	pTlb->desc = M4U_ReadReg32(m4u_base, REG_MMU_DES_RDATA);
	pTlb->tag = M4U_ReadReg32(m4u_base, REG_MMU_PFH_TAG_RDATA);

	return 0;
}

unsigned int m4u_get_pfh_tag(int m4u_id, int set, int page, int way)
{
	mmu_tlb_t tlb;

	m4u_get_pfh_tlb(m4u_id, set, page, way, &tlb);
	return tlb.tag;
}

unsigned int m4u_get_pfh_descriptor(int m4u_id, int set, int page, int way)
{
	mmu_tlb_t tlb;

	m4u_get_pfh_tlb(m4u_id, set, page, way, &tlb);
	return tlb.desc;
}

int m4u_dump_main_tlb(int m4u_id, int m4u_slave_id)
{
	/* M4U related */
	unsigned int i = 0;
	mmu_tlb_t tlb;

	M4ULOG_HIGH("dump main tlb: m4u %d  ====>\n", m4u_id);
	for (i = 0; i < gM4UTagCount[m4u_id]; i++) {
		m4u_get_main_tlb(m4u_id, m4u_slave_id, i, &tlb);
		M4ULOG_HIGH("%d:0x%x:0x%x  ", i, tlb.tag, tlb.desc);
		if ((i + 1) % 8 == 0)
			M4ULOG_HIGH("===\n");
	}

	return 0;
}

int m4u_dump_invalid_main_tlb(int m4u_id, int m4u_slave_id)
{
	unsigned int i = 0;
	mmu_tlb_t tlb;

	M4UMSG("dump inv main tlb=>\n");
	for (i = 0; i < gM4UTagCount[m4u_id]; i++) {
		m4u_get_main_tlb(m4u_id, m4u_slave_id, i, &tlb);
		if ((tlb.tag & (F_MAIN_TLB_VALID_BIT | F_MAIN_TLB_INV_DES_BIT))
		    == (F_MAIN_TLB_VALID_BIT | F_MAIN_TLB_INV_DES_BIT))
			M4ULOG_HIGH("%d:0x%x:0x%x  ", i, tlb.tag, tlb.desc);

	}
	M4ULOG_HIGH("\n");

	return 0;
}

static unsigned int imu_pfh_tag_to_va(int mmu, int set, int way, unsigned int tag)
{
	unsigned int tmp;

	if (tag & F_PFH_TAG_LAYER_BIT)
		return F_PFH_TAG_VA_GET(mmu, tag) | ((set) << 15);

	tmp = F_PFH_TAG_VA_GET(mmu, tag);
	tmp &= F_MMU_PFH_TAG_VA_LAYER0_MSK(mmu);
	tmp |= (set) << 23;
	return tmp;

}


int m4u_dump_pfh_tlb(int m4u_id)
{
	unsigned int regval;
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];
	int result = 0;
	int set_nr, way_nr, set, way;
	int valid;

	set_nr = MMU_SET_NR(m4u_id);
	way_nr = MMU_WAY_NR;

	M4ULOG_HIGH("dump pfh_tlb: m4u %d  ====>\n", m4u_id);

	for (way = 0; way < way_nr; way++) {
		for (set = 0; set < set_nr; set++) {
			int page;
			mmu_tlb_t tlb;

			regval = M4U_ReadReg32(m4u_base, REG_MMU_PFH_VLD(m4u_id, set, way));
			valid = !!(regval & F_MMU_PFH_VLD_BIT(set, way));
			m4u_get_pfh_tlb(m4u_id, set, 0, way, &tlb);
			M4ULOG_HIGH
			("va(0x%x) lay(%d) 16x(%d) sec(%d) pfh(%d) v(%d),set(%d),way(%d), 0x%x:",
			 imu_pfh_tag_to_va(m4u_id, set, way, tlb.tag),
			 !!(tlb.tag & F_PFH_TAG_LAYER_BIT), !!(tlb.tag & F_PFH_TAG_16X_BIT),
			 !!(tlb.tag & F_PFH_TAG_SEC_BIT), !!(tlb.tag & F_PFH_TAG_AUTO_PFH),
			 valid, set, way, tlb.desc);

			for (page = 1; page < 8; page++) {
				m4u_get_pfh_tlb(m4u_id, set, page, way, &tlb);
				M4ULOG_HIGH("0x%x:", tlb.desc);
			}
			M4ULOG_HIGH("\n");
		}
	}

	return result;
}

int m4u_get_pfh_tlb_all(int m4u_id, mmu_pfh_tlb_t *pfh_buf)
{
	unsigned int regval;
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];
	int set_nr, way_nr, set, way;
	int valid;
	int pfh_id = 0;

	set_nr = MMU_SET_NR(m4u_id);
	way_nr = MMU_WAY_NR;

	for (way = 0; way < way_nr; way++) {
		for (set = 0; set < set_nr; set++) {
			int page;
			mmu_tlb_t tlb;

			regval = M4U_ReadReg32(m4u_base, REG_MMU_PFH_VLD(m4u_id, set, way));
			valid = !!(regval & F_MMU_PFH_VLD_BIT(set, way));
			m4u_get_pfh_tlb(m4u_id, set, 0, way, &tlb);

			pfh_buf[pfh_id].tag = tlb.tag;
			pfh_buf[pfh_id].va = imu_pfh_tag_to_va(m4u_id, set, way, tlb.tag);
			pfh_buf[pfh_id].layer = !!(tlb.tag & F_PFH_TAG_LAYER_BIT);
			pfh_buf[pfh_id].x16 = !!(tlb.tag & F_PFH_TAG_16X_BIT);
			pfh_buf[pfh_id].sec = !!(tlb.tag & F_PFH_TAG_SEC_BIT);
			pfh_buf[pfh_id].pfh = !!(tlb.tag & F_PFH_TAG_AUTO_PFH);
			pfh_buf[pfh_id].set = set;
			pfh_buf[pfh_id].way = way;
			pfh_buf[pfh_id].valid = valid;
			pfh_buf[pfh_id].desc[0] = tlb.desc;
			pfh_buf[pfh_id].page_size =
				pfh_buf[pfh_id].layer ? MMU_SMALL_PAGE_SIZE : MMU_SECTION_SIZE;

			for (page = 1; page < MMU_PAGE_PER_LINE; page++) {
				m4u_get_pfh_tlb(m4u_id, set, page, way, &tlb);
				pfh_buf[pfh_id].desc[page] = tlb.desc;
			}
			pfh_id++;
		}
	}

	return 0;
}

int m4u_confirm_main_range_invalidated(int m4u_index, int m4u_slave_id, unsigned int MVAStart,
				       unsigned int MVAEnd)
{
	unsigned int i;
	unsigned int regval;

	/* /> check Main TLB part */
	for (i = 0; i < gM4UTagCount[m4u_index]; i++) {
		regval = m4u_get_main_tag(m4u_index, m4u_slave_id, i);

		if (regval & (F_MAIN_TLB_VALID_BIT)) {
			unsigned int tag_s, tag_e, sa, ea;
			int layer = regval & F_MAIN_TLB_LAYER_BIT;
			int large = regval & F_MAIN_TLB_16X_BIT;

			tag_s = regval & F_MAIN_TLB_VA_MSK;
			sa = MVAStart & (~(PAGE_SIZE - 1));
			ea = MVAEnd | (PAGE_SIZE - 1);

			if (layer) {	/* pte */
				if (large)
					tag_e = tag_s + MMU_LARGE_PAGE_SIZE - 1;
				else
					tag_e = tag_s + PAGE_SIZE - 1;

				if (!((tag_e < sa) || (tag_s > ea))) {
					M4UERR("main: i=%d, idx=0x%x, MVAStart=0x%x, MVAEnd=0x%x, RegValue=0x%x\n",
					 i, m4u_index, MVAStart, MVAEnd, regval);
					return -1;
				}

			} else {
				if (large)
					tag_e = tag_s + MMU_SUPERSECTION_SIZE - 1;
				else
					tag_e = tag_s + MMU_SECTION_SIZE - 1;

				if ((tag_s >= sa) && (tag_e <= ea)) {
					M4UERR("main: i=%d, idx=0x%x, MVAStart=0x%x, MVAEnd=0x%x, RegValue=0x%x\n",
					 i, m4u_index, MVAStart, MVAEnd, regval);
					return -1;
				}
			}
		}
	}
	return 0;
}

int m4u_confirm_range_invalidated(int m4u_index, unsigned int MVAStart, unsigned int MVAEnd)
{
	unsigned int i = 0;
	unsigned int regval;
	unsigned long m4u_base = gM4UBaseAddr[m4u_index];
	int result = 0;
	int set_nr, way_nr, set, way;

	/* /> check Main TLB part */
	result = m4u_confirm_main_range_invalidated(m4u_index, 0, MVAStart, MVAEnd);
	if (result < 0)
		return -1;

	if (m4u_index == 0) {
		result = m4u_confirm_main_range_invalidated(m4u_index, 1, MVAStart, MVAEnd);
		if (result < 0)
			return -1;
	}

	set_nr = MMU_SET_NR(m4u_index);
	way_nr = MMU_WAY_NR;

	for (way = 0; way < way_nr; way++) {
		for (set = 0; set < set_nr; set++) {
			regval = M4U_ReadReg32(m4u_base, REG_MMU_PFH_VLD(m4u_index, set, way));
			if (regval & F_MMU_PFH_VLD_BIT(set, way)) {
				unsigned int tag = m4u_get_pfh_tag(m4u_index, set, 0, way);
				unsigned int tag_s, tag_e, sa, ea;
				int layer = tag & F_PFH_TAG_LAYER_BIT;
				int large = tag & F_PFH_TAG_16X_BIT;

				tag_s = imu_pfh_tag_to_va(m4u_index, set, way, tag);

				sa = MVAStart & (~(PAGE_SIZE - 1));
				ea = MVAEnd | (PAGE_SIZE - 1);

				if (layer) {	/* pte */
					if (large)
						tag_e = tag_s + MMU_LARGE_PAGE_SIZE * 8 - 1;
					else
						tag_e = tag_s + PAGE_SIZE * 8 - 1;

					if (!((tag_e < sa) || (tag_s > ea))) {
						M4UERR
						("main: i=%d, idx=0x%x, MVAStart=0x%x, MVAEnd=0x%x, RegValue=0x%x\n",
						 i, m4u_index, MVAStart, MVAEnd, regval);
						return -1;
					}

				} else {
					if (large)
						tag_e = tag_s + MMU_SUPERSECTION_SIZE * 8 - 1;
					else
						tag_e = tag_s + MMU_SECTION_SIZE * 8 - 1;

					/* if((tag_s>=sa)&&(tag_e<=ea)) */
					if (!((tag_e < sa) || (tag_s > ea))) {
						M4UERR
						("main: i=%d, idx=0x%x, MVAStart=0x%x, MVAEnd=0x%x, RegValue=0x%x\n",
						 i, m4u_index, MVAStart, MVAEnd, regval);
						return -1;
					}
				}
			}
		}
	}

	return result;
}

int m4u_confirm_main_all_invalid(int m4u_index, int m4u_slave_id)
{
	unsigned int i;
	unsigned int regval;

	for (i = 0; i < gM4UTagCount[m4u_index]; i++) {
		regval = m4u_get_main_tag(m4u_index, m4u_slave_id, i);

		if (regval & (F_MAIN_TLB_VALID_BIT)) {
			M4UERR("main: i=%d, idx=0x%x, RegValue=0x%x\n", i, m4u_index, regval);
			return -1;
		}
	}
	return 0;
}

int m4u_confirm_pfh_all_invalid(int m4u_index)
{
	unsigned int regval;
	unsigned long m4u_base = gM4UBaseAddr[m4u_index];
	int set_nr, way_nr, set, way;

	set_nr = MMU_SET_NR(m4u_index);
	way_nr = MMU_WAY_NR;

	for (way = 0; way < way_nr; way++) {
		for (set = 0; set < set_nr; set++) {
			regval = M4U_ReadReg32(m4u_base, REG_MMU_PFH_VLD(m4u_index, set, way));
			if (regval & F_MMU_PFH_VLD_BIT(set, way))
				return -1;

		}
	}
	return 0;
}

int m4u_confirm_all_invalidated(int m4u_index)
{
	if (m4u_confirm_main_all_invalid(m4u_index, 0))
		return -1;

	if (m4u_index == 0) {
		if (m4u_confirm_main_all_invalid(m4u_index, 1))
			return -1;
	}

	if (m4u_confirm_pfh_all_invalid(m4u_index))
		return -1;

	return 0;
}

int m4u_power_on(int m4u_index)
{
	return 0;
}

int m4u_power_off(int m4u_index)
{
	return 0;
}

static int m4u_clock_on(void)
{
	/*
	 * 3.18 enabled MT_CG_INFRA_M4U / MT_CG_INFRA_SMI through mt_clkmgr;
	 * that API does not exist in 6.6.  The M4U register block lives in the
	 * always-on infra domain and the bootloader already leaves its gate
	 * enabled (verified: reads of 0x10205000 return sane values).  Probe
	 * performs a read-back sanity check instead of blindly enabling it.
	 */
	return 0;
}

#if !defined(CONFIG_MTK_CLKMGR)
const char *smi_clk_name[] = {
	"m4u_mm_smi_common", "m4u_mm_smi_larb0", "m4u_vdec_cken", "m4u_vdec_larb1_cken",
	"m4u_cam_larb2", "m4u_venc_1", "m4u_mjc_smi_larb", "m4u_mjc_larb4_asif",
	"m4u_mm_smi_larb5", "m4u_img_larb6", "m4u_mtcmos_dis", "m4u_mtcmos_vde",
	"m4u_mtcmos_ven", "m4u_mtcmos_mjc", "m4u_mtcmos_isp"
};

#endif

/*
 * Direct mmsys clock gate.  Used only when the DT clock provider is absent
 * (which is the case here) and only for larb0/larb5, whose MM domain is kept
 * up by the display stack.
 */
bool m4u_larb_accessible(int larb)
{
	if (larb < 0 || larb >= SMI_LARB_NR)
		return false;
#if M4U_CODEC_ONLY
	/* hard deny display/other LARBs even if the parameter asks for them */
	if (larb != 1 && larb != 3)
		return false;
#endif
	return !!(gM4uLarbMask & BIT(larb));
}

int m4u_larb_gate_on(int larb)
{
	u32 bit;

	if (!m4u_legacy_display_init)
		return -ENODEV;
	if (!m4u_larb_accessible(larb))
		return -EAGAIN;

	switch (larb) {
	case 0:
		bit = MMSYS_GATE_SMI_LARB0;
		break;
	case 5:
		bit = MMSYS_GATE_SMI_LARB5;
		break;
	default:
		/* no mmsys gate for vdec/venc/cam/img/mjc */
		return -EAGAIN;
	}

	if (!gMmsysBase)
		return -ENODEV;

	writel(bit, gMmsysBase + MMSYS_CG_SET);
	return 0;
}

int m4u_larb_gate_off(int larb)
{
	/*
	 * Never clear a gate: these clocks are shared with the display
	 * controller (nikel-disp programs the same mmsys gates directly and
	 * does not use CCF refcounting).  Turning a gate off here would kill
	 * the panel on rmmod.  The module leaves what it enabled on.
	 */
	(void)larb;
	return 0;
}

/* enable the CCF clock at index idx if the provider exists */
static int m4u_clk_idx_on(int idx)
{
	struct clk *c;

	if (idx < 0 || idx >= SMI_CLK_NUM)
		return -EINVAL;
	c = gM4uDev->smi_clk[idx];
	if (!c)
		return -ENODEV;
	return clk_prepare_enable(c);
}

static void m4u_clk_idx_off(int idx)
{
	struct clk *c;

	if (idx < 0 || idx >= SMI_CLK_NUM)
		return;
	c = gM4uDev->smi_clk[idx];
	if (c)
		clk_disable_unprepare(c);
}

static int larb_clock_on(int larb, bool config_mtcmos)
{
	static const int map[SMI_LARB_NR][2] = {
		{ MM_SMI_LARB0, -1 },
		{ VDEC_CKEN, VDEC_LARB1_CKEN },
		{ CAM_LARB2, -1 },
		{ VENC_1, -1 },
		{ MJC_SMI_LARB, MJC_LARB4_ASIF },
		{ MM_SMI_LARB5, -1 },
		{ IMG_LARB6, -1 },
	};
	int i, ret = 0;

	(void)config_mtcmos;	/* MTCMOS/scpsys is not registered */

	gM4uLarbClockOn[larb] = false;

	if (!m4u_larb_accessible(larb)) {
		M4ULOG_MID("larb%d not in larb_mask=0x%x, clock untouched\n",
			   larb, gM4uLarbMask);
		return -EAGAIN;
	}

#if M4U_CODEC_ONLY
	/*
	 * Never write a VDEC/VENC clock-gate register while the MTCMOS domain
	 * is off: vdec_gcon/venc_gcon live inside the powered domain and an
	 * access can hang the interconnect.  Power is read back from SPM only.
	 */
	if (!m4u_domain_on(larb)) {
		M4ULOG_MID("larb%d power domain is off, clock untouched\n", larb);
		return -ENODEV;
	}
#endif

	for (i = 0; i < 2; i++) {
		int idx = map[larb][i];

		if (idx < 0)
			continue;
		if (!gM4uDev->smi_clk[idx])
			continue;
		if (m4u_clk_idx_on(idx)) {
			M4UMSG("error: enable clk %s fail!.\n", smi_clk_name[idx]);
			ret = -EIO;
		}
	}

	/* no CCF provider: fall back to the mmsys gate for larb0/larb5 */
	if (!gM4uDev->smi_clk[map[larb][0]]) {
		int g = m4u_larb_gate_on(larb);

		if (g)
			return g;
	}

	if (ret == 0)
		gM4uLarbClockOn[larb] = true;

	return ret;
}

static int larb_clock_off(int larb, bool config_mtcmos)
{
	static const int map[SMI_LARB_NR][2] = {
		{ MM_SMI_LARB0, -1 },
		{ VDEC_CKEN, VDEC_LARB1_CKEN },
		{ CAM_LARB2, -1 },
		{ VENC_1, -1 },
		{ MJC_SMI_LARB, MJC_LARB4_ASIF },
		{ MM_SMI_LARB5, -1 },
		{ IMG_LARB6, -1 },
	};
	int i;

	(void)config_mtcmos;

	if (!m4u_larb_accessible(larb))
		return -EAGAIN;

#if M4U_CODEC_ONLY
	/* do not touch a gate register in a powered-off domain */
	if (!m4u_domain_on(larb)) {
		gM4uLarbClockOn[larb] = false;
		return -ENODEV;
	}
#endif

	for (i = 0; i < 2; i++) {
		int idx = map[larb][i];

		if (idx < 0)
			continue;
		m4u_clk_idx_off(idx);
	}
	gM4uLarbClockOn[larb] = false;

	return 0;
}

static int larb_clock_all_on(void)
{
	int i;

	for (i = 0; i < SMI_LARB_NR; i++) {
		if (m4u_larb_accessible(i))
			larb_clock_on(i, 0);
	}

	return 0;
}

static int larb_clock_all_off(void)
{
	int i;

	for (i = 0; i < SMI_LARB_NR; i++) {
		if (m4u_larb_accessible(i))
			larb_clock_off(i, 0);
	}

	return 0;
}

void smi_common_clock_on(void)
{
	int ret;

	if (gM4uDev->smi_clk[MM_SMI_COMMON]) {
		ret = m4u_clk_idx_on(MM_SMI_COMMON);
		if (ret)
			M4UMSG("error: enable clk %s fail!.\n", smi_clk_name[MM_SMI_COMMON]);
		return;
	}

	/* CCF provider absent: set the mmsys SMI_COMMON gate directly, but only
	 * in the explicitly opted-in legacy display mode.  The codec-only build
	 * must not write the display subsystem's mmsys gate; the running display
	 * already keeps SMI_COMMON on.
	 */
	if (gMmsysBase && m4u_legacy_display_init)
		writel(MMSYS_GATE_SMI_COMMON, gMmsysBase + MMSYS_CG_SET);
}
EXPORT_SYMBOL(smi_common_clock_on);

void smi_common_clock_off(void)
{
	/*
	 * If we obtained a real CCF clock our clk_enable is balanced by this
	 * clk_disable.  Otherwise leave the bootloader/display gate alone.
	 */
	m4u_clk_idx_off(MM_SMI_COMMON);
}
EXPORT_SYMBOL(smi_common_clock_off);

int m4u_enable_prog_dist_by_id(int port, int id)
{
	unsigned long m4u_base = gM4UBaseAddr[m4u_port_2_m4u_id(port)];

	spin_lock(&gM4u_reg_lock);
	m4uHw_set_field_by_mask(m4u_base, REG_MMU_PROG_DIST(id), F_PF_EN(1), 1);
	spin_unlock(&gM4u_reg_lock);

	return 0;
}

int m4u_disable_prog_dist_by_id(int port, int id)
{
	unsigned long m4u_base = gM4UBaseAddr[m4u_port_2_m4u_id(port)];

	spin_lock(&gM4u_reg_lock);
	m4uHw_set_field_by_mask(m4u_base, REG_MMU_PROG_DIST(id), F_PF_EN(1), 0);
	spin_unlock(&gM4u_reg_lock);

	return 0;
}

int m4u_config_prog_dist(M4U_PORT_ID port, int dir, int dist, int en, int mm_id, int sel)
{
	int i, free_id = -1;
	int m4u_index = m4u_port_2_m4u_id(port);
	unsigned long m4u_base = gM4UBaseAddr[m4u_index];
	unsigned long larb_base;
	unsigned int larb, larb_port;
	M4U_PROG_DIST_T *pProgPfh;

	larb = m4u_port_2_larb_id(port);
	larb_port = m4u_port_2_larb_port(port);
	larb_base = gLarbBaseAddr[larb];

	pProgPfh = gM4UProgPfh[m4u_index];

	mutex_lock(&gM4u_prog_pfh_mutex);

	for (i = 0; i < M4U_PROG_PFH_NUM(m4u_index); i++) {
		if (1 == pProgPfh[i].Enabled) {
			if (port == pProgPfh[i].port && (sel == 0 || pProgPfh[i].sel == 0)) {
				M4UMSG
				("m4u warning: cannot set two direction or difference distance in the same port.\n");
				M4UMSG
				("original value: module = %s, mm_id = %d, dir = %d, dist = %d, sel = %d.\n",
				 m4u_get_port_name(port), mm_id, dir, dist, sel);
				M4UMSG
				("new value: module = %s, mm_id = %d, dir = %d, dist = %d, sel = %d.\n",
				 m4u_get_port_name(pProgPfh[i].port), pProgPfh[i].mm_id,
				 pProgPfh[i].dir, pProgPfh[i].dist, pProgPfh[i].sel);
				free_id = i;
				break;
			}
		} else {
			free_id = i;
			break;
		}
	}

	if (free_id == -1) {
		M4ULOG_MID("warning: can not find available prog pfh reg.\n");
		mutex_unlock(&gM4u_prog_pfh_mutex);
		return -1;
	}

	pProgPfh[free_id].Enabled = 1;
	pProgPfh[free_id].port = port;
	pProgPfh[free_id].mm_id = mm_id;
	pProgPfh[free_id].dir = dir;
	pProgPfh[free_id].dist = dist;
	pProgPfh[free_id].en = en;
	pProgPfh[free_id].sel = sel;
	mutex_unlock(&gM4u_prog_pfh_mutex);

	spin_lock(&gM4u_reg_lock);

	m4uHw_set_field_by_mask(m4u_base, REG_MMU_PROG_DIST(free_id), F_PF_ID_COMP_SEL(1),
				F_PF_ID_COMP_SEL(!!(sel)));

	m4uHw_set_field_by_mask(m4u_base, REG_MMU_PROG_DIST(free_id), F_PF_DIR(1),
				F_PF_DIR(!!(dir)));

	m4uHw_set_field(m4u_base, REG_MMU_PROG_DIST(free_id),
		F_PF_DIST_MSB - F_PF_DIST_LSB + 1, F_PF_DIST_LSB, dist);

	m4uHw_set_field(m4u_base, REG_MMU_PROG_DIST(free_id),
		F_PF_ID_MSB - F_PF_ID_LSB + 1, F_PF_ID_LSB, F_PF_ID(larb, larb_port, mm_id));

	m4uHw_set_field_by_mask(m4u_base, REG_MMU_PROG_DIST(free_id), F_PF_EN(1), F_PF_EN(!!(en)));

	spin_unlock(&gM4u_reg_lock);

	return free_id;
}

int m4u_invalid_prog_dist_by_id(int port)
{
	int i;
	int m4u_index = m4u_port_2_m4u_id(port);
	unsigned long m4u_base = gM4UBaseAddr[m4u_index];
	/*
	 * 6.6 fix: the vendor added the per-slave offset here while
	 * m4u_config_prog_dist() stored at the unoffset index, so entries for
	 * m4u_slave==1 (display) could never be found and the arrays could be
	 * indexed out of bounds.  Hardware REG_MMU_PROG_DIST() is not
	 * per-slave either, so use the same base index as the setter.
	 */
	M4U_PROG_DIST_T *pProgPfh = gM4UProgPfh[m4u_index];

	mutex_lock(&gM4u_prog_pfh_mutex);
	for (i = 0; i < M4U_PROG_PFH_NUM(m4u_index); i++) {
		if (1 == pProgPfh[i].Enabled) {
			if (port == pProgPfh[i].port && pProgPfh[i].sel == 0) {
				pProgPfh[i].Enabled = 0;
				break;
			}
		}
	}
	mutex_unlock(&gM4u_prog_pfh_mutex);

	if (i == M4U_PROG_PFH_NUM(m4u_index)) {
		/* M4UMSG ("m4u info: m4u_invalid_prog_dist_by_id cannot found proj dist set for port %d.\n", port); */
		return -1;
	}

	spin_lock(&gM4u_reg_lock);
	/* set to default value */
	M4U_WriteReg32(m4u_base, REG_MMU_PROG_DIST(i), 0x800);
	spin_unlock(&gM4u_reg_lock);

	return 0;
}

int m4u_insert_seq_range(M4U_PORT_ID port, unsigned int MVAStart, unsigned int MVAEnd)
{
	int i, free_id = -1;
	unsigned int m4u_index;
	unsigned int m4u_slave_id;
	M4U_RANGE_DES_T *pSeq;

	if (port < 0 || port >= gM4u_port_num)
		return -1;

	m4u_index = m4u_port_2_m4u_id(port);
	m4u_slave_id = m4u_port_2_m4u_slave_id(port);
	if (m4u_index >= TOTAL_M4U_NUM || m4u_slave_id >= 2) {
		M4UMSG("%s: bad m4u_index/slave %u/%u\n", __func__, m4u_index, m4u_slave_id);
		return -1;
	}
	pSeq = gM4USeq[m4u_index] + M4U_SEQ_NUM(m4u_index) * m4u_slave_id;

	M4ULOG_MID("m4u_insert_seq_range , module:%s, MVAStart:0x%x, MVAEnd:0x%x\n",
		   m4u_get_port_name(port), MVAStart, MVAEnd);

	if (MVAEnd - MVAStart < PAGE_SIZE) {
		M4ULOG_MID("too small size, skip to insert! module:%s, MVAStart:0x%x, size:%d\n",
			   m4u_get_port_name(port), MVAStart, MVAEnd - MVAStart + 1);
		return free_id;
	}
	/* =============================================== */
	/* every seq range has to align to 1M Bytes */
	MVAStart &= ~M4U_SEQ_ALIGN_MSK;
	MVAEnd |= M4U_SEQ_ALIGN_MSK;

	mutex_lock(&gM4u_seq_mutex);

	/* ================================================================== */
	/* check if the range is overlap with previous ones */

	for (i = 0; i < M4U_SEQ_NUM(m4u_index); i++) {
		if (1 == pSeq[i].Enabled) {
			if (MVAEnd < pSeq[i].MVAStart || MVAStart > pSeq[i].MVAEnd)     /* no overlap */
				continue;
			else {
				M4ULOG_HIGH("insert range overlap!: larb=%d,module=%s\n",
					    m4u_port_2_larb_id(port), m4u_get_port_name(port));
				M4ULOG_HIGH
				("warning: tlb range overlapped with previous ranges, current process=%s,!\n",
				 current->comm);
				M4ULOG_HIGH("module=%s, mva_start=0x%x, mva_end=0x%x\n",
					    m4u_get_port_name(port), MVAStart, MVAEnd);
				M4ULOG_HIGH
				("overlapped range id=%d, module=%s, mva_start=0x%x, mva_end=0x%x\n",
				 i, m4u_get_port_name(pSeq[i].port), pSeq[i].MVAStart,
				 pSeq[i].MVAEnd);
				mutex_unlock(&gM4u_seq_mutex);
				return -1;
			}
		} else
			free_id = i;
	}

	if (free_id == -1) {
		M4ULOG_MID("warning: can not find available range\n");
		mutex_unlock(&gM4u_seq_mutex);
		return -1;
	}
	/* record range information in array */
	pSeq[free_id].Enabled = 1;
	pSeq[free_id].port = port;
	pSeq[free_id].MVAStart = MVAStart;
	pSeq[free_id].MVAEnd = MVAEnd;

	mutex_unlock(&gM4u_seq_mutex);

	/* set the range register */

	MVAStart &= F_SQ_VA_MASK;
	MVAStart |= F_SQ_EN_BIT;
	/* align mvaend to 1M */
	MVAEnd |= ~F_SQ_VA_MASK;

	spin_lock(&gM4u_reg_lock);
	{
		M4U_WriteReg32(gM4UBaseAddr[m4u_index], REG_MMU_SQ_START(m4u_slave_id, free_id), MVAStart);
		M4U_WriteReg32(gM4UBaseAddr[m4u_index], REG_MMU_SQ_END(m4u_slave_id, free_id), MVAEnd);
	}
	spin_unlock(&gM4u_reg_lock);

	return free_id;
}

int m4u_invalid_seq_range_by_id(int port, int seq_id)
{
	int m4u_index;
	int m4u_slave_id;
	unsigned long m4u_base;
	M4U_RANGE_DES_T *pSeq;
	int ret = 0;

	if (port < 0 || port >= gM4u_port_num)
		return -1;

	m4u_index = m4u_port_2_m4u_id(port);
	m4u_slave_id = m4u_port_2_m4u_slave_id(port);
	if (m4u_index >= TOTAL_M4U_NUM || m4u_slave_id >= 2)
		return -1;
	if (seq_id < 0 || seq_id >= M4U_SEQ_NUM(m4u_index))
		return -1;

	m4u_base = gM4UBaseAddr[m4u_index];
	pSeq = gM4USeq[m4u_index] + M4U_SEQ_NUM(m4u_index) * m4u_slave_id;

	mutex_lock(&gM4u_seq_mutex);
	{
		pSeq[seq_id].Enabled = 0;
	}
	mutex_unlock(&gM4u_seq_mutex);

	spin_lock(&gM4u_reg_lock);
	M4U_WriteReg32(m4u_base, REG_MMU_SQ_START(m4u_slave_id, seq_id), 0);
	M4U_WriteReg32(m4u_base, REG_MMU_SQ_END(m4u_slave_id, seq_id), 0);
	spin_unlock(&gM4u_reg_lock);

	return ret;
}

/*
static int m4u_invalid_seq_range_by_mva(int m4u_index, int m4u_slave_id, unsigned int MVAStart, unsigned int MVAEnd)
{
	unsigned int i;
	unsigned int m4u_base = gM4UBaseAddr[m4u_index];
	M4U_RANGE_DES_T *pSeq = gM4USeq[m4u_index] + SEQ_NR_PER_M4U_SLAVE*m4u_slave_id;
	int ret=-1;

	MVAStart &= ~M4U_SEQ_ALIGN_MSK;
	MVAEnd |= M4U_SEQ_ALIGN_MSK;

	mutex_lock(&gM4u_seq_mutex);
	for(i=0; i<SEQ_NR_PER_M4U_SLAVE; i++) {
	if(pSeq[i].Enabled == 1 &&
		pSeq[i].MVAStart>=MVAStart &&
		pSeq[i].MVAEnd <= MVAEnd) {
		pSeq[i].Enabled = 0;
		spin_lock(&gM4u_reg_lock);
		M4U_WriteReg32(m4u_base, REG_MMU_SQ_START(m4u_slave_id,i), 0);
		M4U_WriteReg32(m4u_base, REG_MMU_SQ_END(m4u_slave_id,i), 0);
		spin_unlock(&gM4u_reg_lock);
		break;
	}
	}
	mutex_unlock(&gM4u_seq_mutex);

	return ret;
}
*/

static int _m4u_config_port(int port, int virt, int sec, int dis, int dir)
{
	int m4u_index = m4u_port_2_m4u_id(port);
	/*  unsigned long m4u_base = gM4UBaseAddr[m4u_index]; */
	unsigned long larb_base;
	unsigned int larb, larb_port;
	int ret = 0;

	if (port < 0 || port >= M4U_PORT_UNKNOWN)
		return -EINVAL;

	larb = m4u_port_2_larb_id(port);

	/*
	 * 6.6 codec-only safety: the mask is checked first (this is the only
	 * -EAGAIN path), then the CCF clocks and the read-only SPM power bits.
	 * LARB register access is refused with -ENODEV unless all three agree.
	 * LARB0/LARB5 (display) are hard-denied by m4u_larb_accessible().
	 */
	if (m4u_index == 0 && !m4u_larb_accessible(larb)) {
		pr_warn_ratelimited("[M4U] config_port %s refused: larb%d not allowed (larb_mask=0x%x)\n",
				    m4u_get_port_name(port), larb, gM4uLarbMask);
		return -EAGAIN;
	}

	if (m4u_index == 0 && !m4u_larb_clock_available(larb)) {
		pr_warn_ratelimited("[M4U] config_port %s refused: larb%d CCF clocks unavailable (needs p21 DTB/clk providers)\n",
				    m4u_get_port_name(port), larb);
		return -ENODEV;
	}

	if (m4u_index == 0 && !m4u_domain_on(larb)) {
		pr_warn_ratelimited("[M4U] config_port %s refused: larb%d power domain is OFF (no VDEC/VENC consumer)\n",
				    m4u_get_port_name(port), larb);
		return -ENODEV;
	}

	if (m4u_index == 0 && !gM4uLarbClockOn[larb]) {
		pr_warn_ratelimited("[M4U] config_port %s refused: larb%d clock enable failed/not on\n",
				    m4u_get_port_name(port), larb);
		return -ENODEV;
	}

	if (0 == virt || 1 == sec)
		M4ULOG_HIGH("config_port:%s,v%d,s%d\n", m4u_get_port_name(port), virt, sec);

	/* MMProfileLogEx(M4U_MMP_Events[M4U_MMP_CONFIG_PORT], MMProfileFlagStart, port, virt); */

	/* Prefetch Distance & Direction, one bit for each port, 1:-, 0:+ */

	if (dir != 0 || dis != 1)
		m4u_config_prog_dist(port, dir, dis, 1, 0, 0);
	else
		m4u_invalid_prog_dist_by_id(port);

	if (0 == virt)
		m4u_invalid_prog_dist_by_id(port);

	spin_lock(&gM4u_reg_lock);

	if (m4u_index == 0) {
		int mmu_en = 0;

		larb = m4u_port_2_larb_id(port);
		larb_port = m4u_port_2_larb_port(port);
		larb_base = gLarbBaseAddr[larb];
		if (!larb_base) {
			spin_unlock(&gM4u_reg_lock);
			return -ENODEV;
		}

		/*
		 * Codec-only builds defer all LARB writes to this point, after
		 * clocks and the power domain have been verified.  Program the
		 * port-domain registers once (3.18 init value), then MMU_EN.
		 */
		if (!gM4uLarbInited[larb]) {
			M4U_WriteReg32(larb_base, SMI_LARB_DOMN_0, 0x44444444);
			M4U_WriteReg32(larb_base, SMI_LARB_DOMN_1, 0x44444444);
			M4U_WriteReg32(larb_base, SMI_LARB_DOMN_2, 0x44444444);
			M4U_WriteReg32(larb_base, SMI_LARB_DOMN_3, 0x44444444);
			gM4uLarbInited[larb] = true;
		}

		m4uHw_set_field_by_mask(larb_base, SMI_LARB_MMU_EN,
					F_SMI_MMU_EN(larb_port, 1), F_SMI_MMU_EN(larb_port,
										 !!(virt)));

		m4uHw_set_field_by_mask(larb_base, SMI_LARB_SEC_EN,
					F_SMI_SEC_EN(larb_port, 1), F_SMI_SEC_EN(larb_port,
										 !!(sec)));

		/* multimedia engines will should set domain as 3. */
		/* m4uHw_set_field_by_mask(larb_base, REG_SMI_LARB_DOMN_OF_PORT(larb_port), */
		/* F_SMI_DOMN(larb_port, 0x3), F_SMI_DOMN(larb_port, pM4uPort->domain)); */

		/* debug use */
		mmu_en =
			m4uHw_get_field_by_mask(larb_base, SMI_LARB_MMU_EN, F_SMI_MMU_EN(larb_port, 1));
		if (!!(mmu_en) != virt) {
			M4ULOG_HIGH
			("m4u_config_port error, port=%s, Virtuality=%d, mmu_en=%x (%x, %x)\n",
			 m4u_get_port_name(port), virt, mmu_en, M4U_ReadReg32(larb_base,
									      SMI_LARB_MMU_EN),
			 F_SMI_MMU_EN(larb_port, 1));
		}
	} else {
		larb_port = m4u_port_2_larb_port(port);

		m4uHw_set_field_by_mask(gPericfgBaseAddr, REG_PERIAXI_BUS_CTL3,
					F_PERI_MMU_EN(larb_port, 1), F_PERI_MMU_EN(larb_port,
										   !!(virt)));
	}

	spin_unlock(&gM4u_reg_lock);

	/* MMProfileLogEx(M4U_MMP_Events[M4U_MMP_CONFIG_PORT], MMProfileFlagEnd, dis, dir); */

	return ret;
}

static inline void _m4u_port_clock_toggle(int m4u_index, int larb, int on)
{
	unsigned long long start, end;

	/* MMProfileLogEx(M4U_MMP_Events[M4U_MMP_TOGGLE_CG], MMProfileFlagStart, larb, on); */
	if (m4u_index == 0) {
		start = sched_clock();
		if (on) {
			smi_common_clock_on();
			larb_clock_on(larb, 1);
		} else {
			larb_clock_off(larb, 1);
			smi_common_clock_off();
		}
		end = sched_clock();

		if (end - start > 50000000ULL) {
			/* unit is ns */
			M4ULOG_HIGH("warn: larb%d clock %d time: %lld ns\n", larb, on, end - start);
		}
	}
	/* MMProfileLogEx(M4U_MMP_Events[M4U_MMP_TOGGLE_CG], MMProfileFlagEnd, 0, 0); */
}

int m4u_config_port(M4U_PORT_STRUCT *pM4uPort)	/* native */
{
	M4U_PORT_ID PortID;
	int m4u_index;
	int larb;
	int ret;

	if (!pM4uPort)
		return -EINVAL;

	PortID = pM4uPort->ePortID;
	if (PortID < 0 || PortID >= M4U_PORT_UNKNOWN)
		return -EINVAL;

	/*
	 * Secure (DRM/TEE) ports are not supported: MobiCore, tz_m4u and the
	 * secure pagetable are not ported.  Reject instead of programming
	 * SMI_LARB_SEC_EN without a trustlet, which would black-hole traffic.
	 */
	if (pM4uPort->Security) {
		pr_warn_ratelimited("[M4U] secure port %s refused: TEE/DRM unsupported\n",
				    m4u_get_port_name(PortID));
		return -EOPNOTSUPP;
	}

	m4u_index = m4u_port_2_m4u_id(PortID);
	larb = m4u_port_2_larb_id(PortID);

	_m4u_port_clock_toggle(m4u_index, larb, 1);

	ret = _m4u_config_port(PortID, pM4uPort->Virtuality,
			       pM4uPort->Security, pM4uPort->Distance, pM4uPort->Direction);

	_m4u_port_clock_toggle(m4u_index, larb, 0);

	return ret;
}

void m4u_port_array_init(struct m4u_port_array *port_array)
{
	memset(port_array, 0, sizeof(struct m4u_port_array));
}

int m4u_port_array_add(struct m4u_port_array *port_array, int port, int m4u_en, int secure)
{
	if (port >= M4U_PORT_NR) {
		M4UMSG("error: port_array_add, port=%d, v(%d), s(%d)\n", port, m4u_en, secure);
		return -1;
	}
	port_array->ports[port] = M4U_PORT_ATTR_EN;
	if (m4u_en)
		port_array->ports[port] |= M4U_PORT_ATTR_VIRTUAL;
	if (secure)
		port_array->ports[port] |= M4U_PORT_ATTR_SEC;
	return 0;
}

int m4u_config_port_array(struct m4u_port_array *port_array)
{
	int port, larb, larb_port;
	int ret = 0;

	unsigned int config_larb[SMI_LARB_NR] = { 0 };
	unsigned int regOri[SMI_LARB_NR] = { 0 };
	unsigned int regNew[SMI_LARB_NR] = { 0 };
	unsigned int change = 0;
	unsigned char m4u_port_array[(M4U_PORT_NR + 1) / 2] = { 0 };

	for (port = 0; port < M4U_PORT_NR; port++) {
		if (port_array->ports[port] && M4U_PORT_ATTR_EN != 0) {
			unsigned int value;

			larb = m4u_port_2_larb_id(port);
			if (!m4u_larb_accessible(larb)) {
				pr_warn_ratelimited("[M4U] port_array: skipping %s, larb%d is down\n",
						    m4u_get_port_name(port), larb);
				continue;
			}
			if (!m4u_larb_clock_available(larb) || !m4u_domain_on(larb)) {
				pr_warn_ratelimited("[M4U] port_array: skipping %s, larb%d clock/power not up\n",
						    m4u_get_port_name(port), larb);
				continue;
			}
			larb_port = m4u_port_2_larb_port(port);
			config_larb[larb] |= (1 << larb_port);
			value =
				(!!(port_array->ports[port] & M4U_PORT_ATTR_VIRTUAL)) << larb_port;
			regNew[larb] = (regNew[larb] & (~(1 << larb_port))) | value;

#ifdef M4U_TEE_SERVICE_ENABLE
			{
				unsigned char attr = ((!!value) << 1) | 0x1;

				if (port % 2)
					m4u_port_array[port / 2] |= (attr << 4);
				else
					m4u_port_array[port / 2] |= attr;

			}
#endif
			M4ULOG_LOW("m4u_config_port_array 0, 0x%x, 0x%x, 0x%x, port_array: 0x%x\n",
				   port_array->ports[port], value, regNew[larb],
				   m4u_port_array[port / 2]);
		}
	}



	for (larb = 0; larb < SMI_LARB_NR; larb++) {
		if (0 != config_larb[larb]) {
			_m4u_port_clock_toggle(0, larb, 1);
			if (!gM4uLarbClockOn[larb]) {
				pr_warn_ratelimited("[M4U] port_array: larb%d clock not on, skipping\n",
						    larb);
				_m4u_port_clock_toggle(0, larb, 0);
				config_larb[larb] = 0;
				continue;
			}
#ifdef M4U_TEE_SERVICE_ENABLE
			if (m4u_tee_en)
				change = 1;
			else
#endif
			{
				regOri[larb] = M4U_ReadReg32(gLarbBaseAddr[larb], SMI_LARB_MMU_EN);
				M4ULOG_LOW
				("m4u_config_port_array 2 larb: %d ori reg: 0x%x, new reg: 0x%x\n",
				 larb, regOri[larb], regNew[larb]);
				if (regOri[larb] != regNew[larb])
					change = 1;

			}
		}
	}
	M4ULOG_MID("m4u_config_port_array 1: [0x%x, 0x%x, 0x%x, 0x%x, 0x%x] %d\n", config_larb[0],
		    config_larb[1], config_larb[2], config_larb[3], config_larb[4], change);

#ifdef M4U_TEE_SERVICE_ENABLE
	if (m4u_tee_en && 1 == change) {
		m4u_config_port_array_tee(m4u_port_array);
		for (larb = 0; larb < SMI_LARB_NR; larb++) {
			if (0 != config_larb[larb])
				_m4u_port_clock_toggle(0, larb, 0);

		}
		return ret;
	}
#endif

	for (larb = 0; larb < SMI_LARB_NR; larb++) {

		if (0 != config_larb[larb] && 1 == change) {
			M4ULOG_MID("m4u_config_port_array larb: %d ori reg: 0x%x, new reg: 0x%x\n",
				   larb, regOri[larb], regNew[larb]);
			spin_lock(&gM4u_reg_lock);
			m4uHw_set_field_by_mask(gLarbBaseAddr[larb], SMI_LARB_MMU_EN,
						config_larb[larb], regNew[larb]);
			spin_unlock(&gM4u_reg_lock);
		}
		if (0 != config_larb[larb])
			_m4u_port_clock_toggle(0, larb, 0);

	}

	return ret;
}

void m4u_get_perf_counter(int m4u_index, int m4u_slave_id, M4U_PERF_COUNT *pM4U_perf_count)
{
	unsigned long m4u_base = gM4UBaseAddr[m4u_index];

	pM4U_perf_count->transaction_cnt = M4U_ReadReg32(m4u_base, REG_MMU_ACC_CNT(m4u_slave_id));
	/* Transaction access count */
	pM4U_perf_count->main_tlb_miss_cnt =
		M4U_ReadReg32(m4u_base, REG_MMU_MAIN_MSCNT(m4u_slave_id));
	/* Main TLB miss count */
	pM4U_perf_count->pfh_tlb_miss_cnt = M4U_ReadReg32(m4u_base, REG_MMU_PF_MSCNT);  /* /> Prefetch TLB miss count */
	pM4U_perf_count->pfh_cnt = M4U_ReadReg32(m4u_base, REG_MMU_PF_CNT);     /* /> Prefetch count */
	pM4U_perf_count->rs_perf_cnt = M4U_ReadReg32(m4u_base, REG_MMU_RS_PERF_CNT(m4u_slave_id));
}

int m4u_monitor_start(int m4u_id)
{
	unsigned long m4u_base = gM4UBaseAddr[m4u_id];

	M4UINFO("====m4u_monitor_start: %d======\n", m4u_id);
	/* clear GMC performance counter */
	m4uHw_set_field_by_mask(m4u_base, REG_MMU_CTRL_REG,
				F_MMU_CTRL_MONITOR_CLR(1), F_MMU_CTRL_MONITOR_CLR(1));
	m4uHw_set_field_by_mask(m4u_base, REG_MMU_CTRL_REG,
				F_MMU_CTRL_MONITOR_CLR(1), F_MMU_CTRL_MONITOR_CLR(0));

	/* enable GMC performance monitor */
	m4uHw_set_field_by_mask(m4u_base, REG_MMU_CTRL_REG,
				F_MMU_CTRL_MONITOR_EN(1), F_MMU_CTRL_MONITOR_EN(1));
	return 0;
}

int m4u_monitor_stop(int m4u_id)
{
	M4U_PERF_COUNT cnt;
	int m4u_index = m4u_id;
	unsigned long m4u_base = gM4UBaseAddr[m4u_index];

	M4UINFO("====m4u_monitor_stop: %d======\n", m4u_id);
	/* disable GMC performance monitor */
	m4uHw_set_field_by_mask(m4u_base, REG_MMU_CTRL_REG,
				F_MMU_CTRL_MONITOR_EN(1), F_MMU_CTRL_MONITOR_EN(0));

	m4u_get_perf_counter(m4u_index, 0, &cnt);
	/* read register get the count */
	M4ULOG_MID("[M4U%d-%d] total:%u, main miss:%u, pfh miss(walk):%u, auto pfh:%u\n",
		   m4u_id, 0,
		   cnt.transaction_cnt, cnt.main_tlb_miss_cnt, cnt.pfh_tlb_miss_cnt, cnt.pfh_cnt);

	return 0;
}

void m4u_print_perf_counter(int m4u_index, int m4u_slave_id, const char *msg)
{
	M4U_PERF_COUNT cnt;

	M4UINFO("====m4u performance count for %s m4u%d_%d======\n", msg, m4u_index, m4u_slave_id);
	m4u_get_perf_counter(m4u_index, m4u_slave_id, &cnt);
	M4UINFO("total trans=%u, main_miss=%u, pfh_miss=%u, pfh_cnt=%u, rs_perf_cnt=%u\n",
		cnt.transaction_cnt, cnt.main_tlb_miss_cnt, cnt.pfh_tlb_miss_cnt, cnt.pfh_cnt,
		cnt.rs_perf_cnt);
}


#define M4U_REG_BACKUP_SIZE     (100*sizeof(unsigned int))
static unsigned int *pM4URegBackUp;
static void *pM4UProtectVA_raw;
static unsigned int gM4u_reg_backup_real_size;

#define __M4U_BACKUP(base, reg, back)    ((back) = M4U_ReadReg32(base, reg))
void __M4U_RESTORE(unsigned long base, unsigned int reg, unsigned int back)
{
	M4U_WriteReg32(base, reg, back);
}

int m4u_reg_backup(void)
{
	unsigned int *pReg = pM4URegBackUp;
	unsigned long m4u_base;
	int m4u_id, m4u_slave;
	int seq, mau;
	unsigned int real_size;
	int dist;

	for (m4u_id = 0; m4u_id < TOTAL_M4U_NUM; m4u_id++) {
		m4u_base = gM4UBaseAddr[m4u_id];
		__M4U_BACKUP(m4u_base, REG_MMUg_PT_BASE, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMUg_PT_BASE_SEC, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_SEC_ABORT_INFO, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_STANDARD_AXI_MODE, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_PRIORITY, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_DCM_DIS, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_WR_LEN, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_HW_DEBUG, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_NON_BLOCKING_DIS, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_LEGACY_4KB_MODE, *(pReg++));
		for (dist = 0; dist < MMU_TOTAL_PROG_DIST_NR; dist++)
			__M4U_BACKUP(m4u_base, REG_MMU_PROG_DIST(dist), *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_CTRL_REG, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_IVRP_PADDR, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_INT_L2_CONTROL, *(pReg++));
		__M4U_BACKUP(m4u_base, REG_MMU_INT_MAIN_CONTROL, *(pReg++));

		for (m4u_slave = 0; m4u_slave < M4U_SLAVE_NUM(m4u_id); m4u_slave++) {
			for (seq = 0; seq < M4U_SEQ_NUM(m4u_id); seq++) {
				__M4U_BACKUP(m4u_base, REG_MMU_SQ_START(m4u_slave, seq), *(pReg++));
				__M4U_BACKUP(m4u_base, REG_MMU_SQ_END(m4u_slave, seq), *(pReg++));
			}

			for (mau = 0; mau < MAU_NR_PER_M4U_SLAVE; mau++) {
				__M4U_BACKUP(m4u_base, REG_MMU_MAU_START(m4u_slave, mau),
					     *(pReg++));
				__M4U_BACKUP(m4u_base, REG_MMU_MAU_START_BIT32(m4u_slave, mau),
					     *(pReg++));
				__M4U_BACKUP(m4u_base, REG_MMU_MAU_END(m4u_slave, mau), *(pReg++));
				__M4U_BACKUP(m4u_base, REG_MMU_MAU_END_BIT32(m4u_slave, mau),
					     *(pReg++));
				__M4U_BACKUP(m4u_base, REG_MMU_MAU_PORT_EN(m4u_slave, mau),
					     *(pReg++));
			}
			__M4U_BACKUP(m4u_base, REG_MMU_MAU_LARB_EN(m4u_slave), *(pReg++));
			__M4U_BACKUP(m4u_base, REG_MMU_MAU_IO(m4u_slave), *(pReg++));
			__M4U_BACKUP(m4u_base, REG_MMU_MAU_RW(m4u_slave), *(pReg++));
			__M4U_BACKUP(m4u_base, REG_MMU_MAU_VA(m4u_slave), *(pReg++));
		}
	}

	/* check register size (to prevent overflow) */
	real_size = (pReg - pM4URegBackUp);
	if (real_size > M4U_REG_BACKUP_SIZE)
		m4u_aee_print("m4u_reg overflow! %d>%d\n", real_size, (int)M4U_REG_BACKUP_SIZE);

	gM4u_reg_backup_real_size = real_size;

	return 0;
}

int m4u_reg_restore(void)
{
	unsigned int *pReg = pM4URegBackUp;
	unsigned long m4u_base;
	int m4u_id, m4u_slave;
	int seq, mau;
	unsigned int real_size;
	int dist;

	for (m4u_id = 0; m4u_id < TOTAL_M4U_NUM; m4u_id++) {
		m4u_base = gM4UBaseAddr[m4u_id];
		__M4U_RESTORE(m4u_base, REG_MMUg_PT_BASE, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMUg_PT_BASE_SEC, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_SEC_ABORT_INFO, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_STANDARD_AXI_MODE, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_PRIORITY, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_DCM_DIS, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_WR_LEN, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_HW_DEBUG, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_NON_BLOCKING_DIS, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_LEGACY_4KB_MODE, *(pReg++));
		for (dist = 0; dist < MMU_TOTAL_PROG_DIST_NR; dist++)
			__M4U_RESTORE(m4u_base, REG_MMU_PROG_DIST(dist), *(pReg++));

		__M4U_RESTORE(m4u_base, REG_MMU_CTRL_REG, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_IVRP_PADDR, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_INT_L2_CONTROL, *(pReg++));
		__M4U_RESTORE(m4u_base, REG_MMU_INT_MAIN_CONTROL, *(pReg++));

		for (m4u_slave = 0; m4u_slave < M4U_SLAVE_NUM(m4u_id); m4u_slave++) {

			for (seq = 0; seq < M4U_SEQ_NUM(m4u_id); seq++) {
				__M4U_RESTORE(m4u_base, REG_MMU_SQ_START(m4u_slave, seq),
					      *(pReg++));
				__M4U_RESTORE(m4u_base, REG_MMU_SQ_END(m4u_slave, seq), *(pReg++));
			}

			for (mau = 0; mau < MAU_NR_PER_M4U_SLAVE; mau++) {
				__M4U_RESTORE(m4u_base, REG_MMU_MAU_START(m4u_slave, mau),
					      *(pReg++));
				__M4U_RESTORE(m4u_base, REG_MMU_MAU_START_BIT32(m4u_slave, mau),
					      *(pReg++));
				__M4U_RESTORE(m4u_base, REG_MMU_MAU_END(m4u_slave, mau), *(pReg++));
				__M4U_RESTORE(m4u_base, REG_MMU_MAU_END_BIT32(m4u_slave, mau),
					      *(pReg++));
				__M4U_RESTORE(m4u_base, REG_MMU_MAU_PORT_EN(m4u_slave, mau),
					      *(pReg++));
			}
			__M4U_RESTORE(m4u_base, REG_MMU_MAU_LARB_EN(m4u_slave), *(pReg++));
			__M4U_RESTORE(m4u_base, REG_MMU_MAU_IO(m4u_slave), *(pReg++));
			__M4U_RESTORE(m4u_base, REG_MMU_MAU_RW(m4u_slave), *(pReg++));
			__M4U_RESTORE(m4u_base, REG_MMU_MAU_VA(m4u_slave), *(pReg++));
		}
	}

	/* check register size (to prevent overflow) */
	real_size = (pReg - pM4URegBackUp);
	if (real_size != gM4u_reg_backup_real_size)
		m4u_aee_print("m4u_reg_retore %d!=%d\n", real_size, gM4u_reg_backup_real_size);

	return 0;
}


static void larb_backup(unsigned int larb_idx)
{
	if (larb_idx >= SMI_LARB_NR) {
		M4UMSG("error: %s larb_idx = %d\n", __func__, larb_idx);
		return;
	}
	if (!m4u_larb_accessible(larb_idx))
		return;

	/*
	 * The 3.18 backup/restore of SMI_LARB_MMU_EN/SEC_EN/DOMN_* was already
	 * compiled out in the vendor tree, so there is nothing to save.  The
	 * only observable effect was a debug print.  Keep that.
	 */
	M4UINFO("larb(%d) backup (no-op)\n", larb_idx);
}

static void larb_restore(unsigned int larb_idx)
{
	if (larb_idx >= SMI_LARB_NR) {
		M4UMSG("error: %s larb_idx = %d\n", __func__, larb_idx);
		return;
	}
	if (!m4u_larb_accessible(larb_idx))
		return;

	M4UINFO("larb(%d) restore (no-op)\n", larb_idx);
}

static unsigned int larb0_cnt;

void m4u_larb0_enable(char *name)
{
	M4UMSG("m4u_larb0_enable, refcnt: %d, %s\n", larb0_cnt, name);

	mutex_lock(&m4u_larb0_mutex);
	larb_clock_on(0, 1);
	if (0 == larb0_cnt)
		larb_restore(0);

	larb0_cnt++;
	mutex_unlock(&m4u_larb0_mutex);
}

void m4u_larb0_disable(char *name)
{
	M4UMSG("m4u_larb0_disable, refcnt: %d, %s\n", larb0_cnt, name);

	mutex_lock(&m4u_larb0_mutex);
	larb0_cnt--;
	if (0 == larb0_cnt)
		larb_backup(0);

	larb_clock_off(0, 1);
	mutex_unlock(&m4u_larb0_mutex);
}

void m4u_print_port_status(struct seq_file *seq, int only_print_active)
{
	int port, mmu_en = 0, sec;
	int m4u_index, larb, larb_port;
	unsigned long larb_base;

	M4U_PRINT_LOG_OR_SEQ(seq, "m4u_print_port_status ========>\n");

	smi_common_clock_on();
	larb_clock_all_on();

	for (port = 0; port < gM4u_port_num; port++) {
		m4u_index = m4u_port_2_m4u_id(port);
		if (m4u_index == 0) {
			larb = m4u_port_2_larb_id(port);
			larb_port = m4u_port_2_larb_port(port);
			if (!m4u_larb_accessible(larb)) {
				if (!only_print_active)
					M4U_PRINT_LOG_OR_SEQ(seq, "%s(off),",
							     m4u_get_port_name(port));
				continue;
			}
			if (!gM4uLarbClockOn[larb]) {
				if (!only_print_active)
					M4U_PRINT_LOG_OR_SEQ(seq, "%s(clockoff),",
							     m4u_get_port_name(port));
				continue;
			}
			larb_base = gLarbBaseAddr[larb];

			mmu_en =
				m4uHw_get_field_by_mask(larb_base, SMI_LARB_MMU_EN,
							F_SMI_MMU_EN(larb_port, 1));
			sec =
				m4uHw_get_field_by_mask(larb_base, SMI_LARB_SEC_EN,
							F_SMI_SEC_EN(larb_port, 1));

		} else {
			larb_port = m4u_port_2_larb_port(port);

			mmu_en =
				m4uHw_get_field_by_mask(gPericfgBaseAddr, REG_PERIAXI_BUS_CTL3,
							F_PERI_MMU_EN(larb_port, 1));
		}

		if (only_print_active && !mmu_en)
			continue;

		M4U_PRINT_LOG_OR_SEQ(seq, "%s(%d),", m4u_get_port_name(port), !!mmu_en);
	}

	larb_clock_all_off();
	smi_common_clock_off();

	M4U_PRINT_LOG_OR_SEQ(seq, "\n");
}

/*
static int m4u_enable_prefetch(M4U_PORT_ID PortID)
{
    unsigned long m4u_base = gM4UBaseAddr[m4u_port_2_m4u_id(PortID)];
    m4uHw_set_field_by_mask(m4u_base, REG_MMU_CTRL_REG, F_MMU_CTRL_PFH_DIS(1), F_MMU_CTRL_PFH_DIS(0));
    return 0;
}

static int m4u_disable_prefetch(M4U_PORT_ID PortID)
{
    unsigned long m4u_base = gM4UBaseAddr[m4u_port_2_m4u_id(PortID)];
    m4uHw_set_field_by_mask(m4u_base, REG_MMU_CTRL_REG, F_MMU_CTRL_PFH_DIS(1), F_MMU_CTRL_PFH_DIS(1));

    return 0;
}

static int m4u_enable_error_hang(int m4u_id)
{
    unsigned long m4u_base = gM4UBaseAddr[m4u_id];
    m4uHw_set_field_by_mask(m4u_base, REG_MMU_CTRL_REG, F_MMU_CTRL_INT_HANG_en(1), F_MMU_CTRL_INT_HANG_en(1));

    return 0;
}

static int m4u_disable_error_hang(int m4u_id)
{
    unsigned long m4u_base = gM4UBaseAddr[m4u_id];
    m4uHw_set_field_by_mask(m4u_base, REG_MMU_CTRL_REG, F_MMU_CTRL_INT_HANG_en(1), F_MMU_CTRL_INT_HANG_en(0));

    return 0;
}
*/

int m4u_register_reclaim_callback(int port, m4u_reclaim_mva_callback_t *fn, void *data)
{
	if (port >= M4U_PORT_UNKNOWN) {
		M4UMSG("%s fail, port=%d\n", __func__, port);
		return -1;
	}
	gM4uPort[port].reclaim_fn = fn;
	gM4uPort[port].reclaim_data = data;
	return 0;
}

int m4u_unregister_reclaim_callback(int port)
{
	if (port >= M4U_PORT_UNKNOWN) {
		M4UMSG("%s fail, port=%d\n", __func__, port);
		return -1;
	}
	gM4uPort[port].reclaim_fn = NULL;
	gM4uPort[port].reclaim_data = NULL;
	return 0;
}

int m4u_reclaim_notify(int port, unsigned int mva, unsigned int size)
{
	int i;

	for (i = 0; i < M4U_PORT_UNKNOWN; i++) {
		if (gM4uPort[i].reclaim_fn)
			gM4uPort[i].reclaim_fn(port, mva, size, gM4uPort[i].reclaim_data);
	}
	return 0;
}

int m4u_register_fault_callback(int port, m4u_fault_callback_t *fn, void *data)
{
	if (port >= M4U_PORT_UNKNOWN) {
		M4UMSG("%s fail, port=%d\n", __func__, port);
		return -1;
	}
	gM4uPort[port].fault_fn = fn;
	gM4uPort[port].fault_data = data;
	return 0;
}

int m4u_unregister_fault_callback(int port)
{
	if (port >= M4U_PORT_UNKNOWN) {
		M4UMSG("%s fail, port=%d\n", __func__, port);
		return -1;
	}
	gM4uPort[port].fault_fn = NULL;
	gM4uPort[port].fault_data = NULL;
	return 0;
}

int m4u_enable_tf(int port, bool fgenable)
{
	gM4uPort[port].enable_tf = fgenable;
	return 0;
}

/* ============================================================================== */
static struct timer_list m4u_isr_pause_timer;

static void m4u_isr_restart(struct timer_list *t)
{
	(void)t;
	M4UMSG("restart m4u irq\n");
	m4u_intr_modify_all(1);
}

static int m4u_isr_pause_timer_init(void)
{
	timer_setup(&m4u_isr_pause_timer, m4u_isr_restart, 0);
	return 0;
}

static int m4u_isr_pause(int delay)
{
	m4u_intr_modify_all(0); /* disable all intr */
	mod_timer(&m4u_isr_pause_timer, jiffies + delay * HZ);
	M4UMSG("warning: stop m4u irq for %ds\n", delay);
	return 0;
}

static void m4u_isr_record(void)
{
	static int m4u_isr_cnt;
	static unsigned long first_jiffies;

	/* we allow one irq in 1s, or we will disable them after 5s. */
	if (!m4u_isr_cnt || time_after(jiffies, first_jiffies + m4u_isr_cnt * HZ)) {
		m4u_isr_cnt = 1;
		first_jiffies = jiffies;
	} else {
		m4u_isr_cnt++;
		if (m4u_isr_cnt >= 5) {
			/* 5 irqs come in 5s, too many ! */
			/* disable irq for a while, to avoid HWT timeout */
			m4u_isr_pause(10);
			m4u_isr_cnt = 0;
		}
	}
}

#define MMU_INT_REPORT(mmu, mmu_2nd_id, id) M4UMSG("iommu%d_%d " #id "(0x%x) int happens!!\n", mmu, mmu_2nd_id, id)

irqreturn_t MTK_M4U_isr(int irq, void *dev_id)
{
	unsigned long m4u_base;
	unsigned int m4u_index;

	if (irq == gM4uDev->irq_num[0]) {
		m4u_base = gM4UBaseAddr[0];
		m4u_index = 0;
#if TOTAL_M4U_NUM > 1
	} else if (irq == gM4uDev->irq_num[1]) {
		m4u_base = gM4UBaseAddr[1];
		m4u_index = 1;
#endif
	} else {
		M4UMSG("MTK_M4U_isr(), Invalid irq number %d\n", irq);
		return IRQ_NONE;
	}

	{
		/* L2 interrupt */
		unsigned int regval = M4U_ReadReg32(m4u_base, REG_MMU_L2_FAULT_ST);

		M4UMSG("m4u L2 interrupt sta=0x%x\n", regval);

		if (regval & F_INT_L2_MULTI_HIT_FAULT)
			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_MULTI_HIT_FAULT);

		if (regval & F_INT_L2_TABLE_WALK_FAULT) {
			unsigned int fault_va, layer;

			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_TABLE_WALK_FAULT);
			fault_va = M4U_ReadReg32(m4u_base, REG_MMU_TBWALK_FAULT_VA);
			layer = fault_va & 1;
			fault_va &= (~1);
			m4u_aee_print("L2 table walk fault: mva=0x%x, layer=%d\n", fault_va, layer);
		}

		if (regval & F_INT_L2_PFH_DMA_FIFO_OVERFLOW)
			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_PFH_DMA_FIFO_OVERFLOW);

		if (regval & F_INT_L2_MISS_DMA_FIFO_OVERFLOW)
			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_MISS_DMA_FIFO_OVERFLOW);

		if (regval & F_INT_L2_INVALD_DONE)
			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_INVALD_DONE);

		if (regval & F_INT_L2_PFH_OUT_FIFO_ERROR)
			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_PFH_OUT_FIFO_ERROR);

		if (regval & F_INT_L2_PFH_IN_FIFO_ERROR)
			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_PFH_IN_FIFO_ERROR);

		if (regval & F_INT_L2_MISS_OUT_FIFO_ERROR)
			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_MISS_OUT_FIFO_ERROR);

		if (regval & F_INT_L2_MISS_IN_FIFO_ERR)
			MMU_INT_REPORT(m4u_index, 0, F_INT_L2_MISS_IN_FIFO_ERR);

	}

	{
		unsigned int IntrSrc = M4U_ReadReg32(m4u_base, REG_MMU_MAIN_FAULT_ST);
		int m4u_slave_id;
		unsigned int regval;
		int layer, write, m4u_port;
		unsigned int fault_mva, fault_pa;

		M4UMSG("m4u main interrupt happened: sta=0x%x\n", IntrSrc);

		if (IntrSrc & (F_INT_MMU0_MAIN_MSK | F_INT_MMU0_MAU_MSK))
			m4u_slave_id = 0;
		else if (IntrSrc & (F_INT_MMU1_MAIN_MSK | F_INT_MMU1_MAU_MSK))
			m4u_slave_id = 1;
		else {
			M4UMSG("m4u interrupt error: status = 0x%x\n", IntrSrc);
			m4u_clear_intr(m4u_index);
			return 0;
		}

		/* read error info from registers */
		fault_mva = M4U_ReadReg32(m4u_base, REG_MMU_FAULT_VA(m4u_slave_id));
		layer = !!(fault_mva & F_MMU_FAULT_VA_LAYER_BIT);
		write = !!(fault_mva & F_MMU_FAULT_VA_WRITE_BIT);
		fault_mva &= F_MMU_FAULT_VA_MSK;
		fault_pa = M4U_ReadReg32(m4u_base, REG_MMU_INVLD_PA(m4u_slave_id));
		regval = M4U_ReadReg32(m4u_base, REG_MMU_INT_ID(m4u_slave_id));
		m4u_port = m4u_get_port_by_tf_id(m4u_index, regval);

		/* dump something quickly */
		/* m4u_dump_rs_info(m4u_index, m4u_slave_id); */
		m4u_dump_invalid_main_tlb(m4u_index, m4u_slave_id);
		/* m4u_dump_reg(m4u_index, 0x860); */
		/* m4u_dump_main_tlb(m4u_index, 0); */
		/* m4u_dump_pfh_tlb(m4u_index); */

		if (IntrSrc & F_INT_TRANSLATION_FAULT(m4u_slave_id)) {
			int bypass_DISP_TF = 0;

			MMU_INT_REPORT(m4u_index, m4u_slave_id,
				       F_INT_TRANSLATION_FAULT(m4u_slave_id));
			M4UMSG("fault: port=%s, mva=0x%x, pa=0x%x, layer=%d, wr=%d, 0x%x\n",
			       m4u_get_port_name(m4u_port), fault_mva, fault_pa, layer, write,
			       regval);

			if (M4U_PORT_DISP_OVL0 == m4u_port || M4U_PORT_DISP_OVL1 == m4u_port) {
				unsigned int valid_mva = 0;
				unsigned int valid_size = 0;
				unsigned int valid_mva_end = 0;

				m4u_query_mva_info(fault_mva - 1, 0, &valid_mva, &valid_size);
				if (0 != valid_mva && 0 != valid_size)
					valid_mva_end = valid_mva + valid_size;

				if (0 != valid_mva_end && fault_mva < valid_mva_end + SZ_4K) {
					M4UMSG("bypass disp TF, valid mva=0x%x, size=0x%x, mva_end=0x%x\n",
					 valid_mva, valid_size, valid_mva_end);
					bypass_DISP_TF = 1;
				}
			}

			if (gM4uPort[m4u_port].enable_tf == 1 && bypass_DISP_TF == 0) {
				m4u_dump_pte_nolock(m4u_get_domain_by_port(m4u_port), fault_mva);

				m4u_print_port_status(NULL, 1);


				/* call user's callback to dump user registers */
				if (m4u_port < M4U_PORT_UNKNOWN && gM4uPort[m4u_port].fault_fn) {
					gM4uPort[m4u_port].fault_fn(m4u_port, fault_mva,
								    gM4uPort[m4u_port].fault_data);
				}

				m4u_dump_buf_info(NULL);
				m4u_aee_print(
					"\nCRDISPATCH_KEY:M4U_%s\ntranslation fault: port=%s, mva=0x%x, pa=0x%x\n",
				 m4u_get_port_name(m4u_port), m4u_get_port_name(m4u_port),
				 fault_mva, fault_pa);
			}
			MMProfileLogEx(M4U_MMP_Events[M4U_MMP_M4U_ERROR], MMProfileFlagPulse,
				       m4u_port, fault_mva);
		}
		if (IntrSrc & F_INT_MAIN_MULTI_HIT_FAULT(m4u_slave_id)) {
			MMU_INT_REPORT(m4u_index, m4u_slave_id,
				       F_INT_MAIN_MULTI_HIT_FAULT(m4u_slave_id));
		}
		if (IntrSrc & F_INT_INVALID_PHYSICAL_ADDRESS_FAULT(m4u_slave_id)) {
			if (!(IntrSrc & F_INT_TRANSLATION_FAULT(m4u_slave_id))) {
				MMU_INT_REPORT(m4u_index, m4u_slave_id,
					       F_INT_INVALID_PHYSICAL_ADDRESS_FAULT(m4u_slave_id));

			}
		}
		if (IntrSrc & F_INT_ENTRY_REPLACEMENT_FAULT(m4u_slave_id)) {
			MMU_INT_REPORT(m4u_index, m4u_slave_id,
				       F_INT_ENTRY_REPLACEMENT_FAULT(m4u_slave_id));
		}
		if (IntrSrc & F_INT_TLB_MISS_FAULT(m4u_slave_id))
			MMU_INT_REPORT(m4u_index, m4u_slave_id, F_INT_TLB_MISS_FAULT(m4u_slave_id));

		if (IntrSrc & F_INT_MISS_FIFO_ERR(m4u_slave_id))
			MMU_INT_REPORT(m4u_index, m4u_slave_id, F_INT_MISS_FIFO_ERR(m4u_slave_id));

		if (IntrSrc & F_INT_PFH_FIFO_ERR(m4u_slave_id))
			MMU_INT_REPORT(m4u_index, m4u_slave_id, F_INT_PFH_FIFO_ERR(m4u_slave_id));


		if (IntrSrc & F_INT_MAU(m4u_slave_id, 0)) {
			MMU_INT_REPORT(m4u_index, m4u_slave_id, F_INT_MAU(m4u_slave_id, 0));
			__mau_dump_status(m4u_index, m4u_slave_id, 0);
		}

		if (IntrSrc & F_INT_MAU(m4u_slave_id, 1)) {
			MMU_INT_REPORT(m4u_index, m4u_slave_id, F_INT_MAU(m4u_slave_id, 1));
			__mau_dump_status(m4u_index, m4u_slave_id, 1);
		}

		if (IntrSrc & F_INT_MAU(m4u_slave_id, 2)) {
			MMU_INT_REPORT(m4u_index, m4u_slave_id, F_INT_MAU(m4u_slave_id, 2));
			__mau_dump_status(m4u_index, m4u_slave_id, 2);
		}

		if (IntrSrc & F_INT_MAU(m4u_slave_id, 3)) {
			MMU_INT_REPORT(m4u_index, m4u_slave_id, F_INT_MAU(m4u_slave_id, 3));
			__mau_dump_status(m4u_index, m4u_slave_id, 3);
		}

		m4u_clear_intr(m4u_index);
		m4u_isr_record();
	}

	return IRQ_HANDLED;
}

m4u_domain_t *m4u_get_domain_by_port(M4U_PORT_ID port)
{
	return &gM4uDomain;
}

m4u_domain_t *m4u_get_domain_by_id(int id)
{
	return &gM4uDomain;
}

int m4u_get_domain_nr(void)
{
	return 1;
}

int m4u_reg_init(m4u_domain_t *m4u_domain, unsigned long ProtectPA, int m4u_id)
{
	unsigned int regval;
	int i;

	M4UINFO("m4u_reg_init, ProtectPA = 0x%lx\n", ProtectPA);

	/* m4u clock is in infra domain, we never close this clock. */
	m4u_clock_on();

#ifdef M4U_FPGAPORTING
#if 1
	if (0 == m4u_id) {
		unsigned long MMconfigBaseAddr;
		struct device_node *node = NULL;

		node = of_find_compatible_node(NULL, NULL, "mediatek,mmsys_config");
		MMconfigBaseAddr = (unsigned long)of_iomap(node, 0);
		M4UINFO("MMconfigBaseAddr: 0x%lx\n", MMconfigBaseAddr);
		M4U_WriteReg32(MMconfigBaseAddr, 0x108, 0xffffffff);
	}
	if (0 == m4u_id) {
		unsigned long MMconfigBaseAddr;
		struct device_node *node = NULL;

		node = of_find_compatible_node(NULL, NULL, "mediatek,camsys_config");
		MMconfigBaseAddr = (unsigned long)of_iomap(node, 0);
		M4UINFO("CAMSYS_CONFIG: 0x%lx\n", MMconfigBaseAddr);
		M4U_WriteReg32(MMconfigBaseAddr, 0x8, 0xffffffff);
	}
	if (0 == m4u_id) {
		unsigned long MMconfigBaseAddr;
		struct device_node *node = NULL;

		node = of_find_compatible_node(NULL, NULL, "mediatek,imgsys_config");
		MMconfigBaseAddr = (unsigned long)of_iomap(node, 0);
		M4UINFO("IMGSYS_CONFIG: 0x%lx\n", MMconfigBaseAddr);
		M4U_WriteReg32(MMconfigBaseAddr, 0x8, 0xffffffff);
	}
#endif
#endif

	/* ============================================= */
	/* SMI registers */
	/* ============================================= */
	/*bus selection:
	   control which m4u_slave each larb routes to.
	   this register is in smi_common domain
	   Threre is only one AXI channel in K2, so don't need to set
	 */
	/* ========================================= */
	/* larb init */
	/* ========================================= */
	if (0 == m4u_id) {
		struct device_node *node = NULL;
		unsigned long InfraConfigBaseAddr;

		for (i = 0; i < SMI_LARB_NR; i++) {
			node = of_find_compatible_node(NULL, NULL, gM4U_SMILARB[i]);
			if (NULL == node) {
				M4UMSG("init larb %d: DT node missing\n", i);
				gLarbBaseAddr[i] = 0;
				continue;
			}

			gLarbBaseAddr[i] = (unsigned long)of_iomap(node, 0);
			if (!gLarbBaseAddr[i]) {
				M4UMSG("init larb %d: of_iomap failed\n", i);
				continue;
			}

			if (!m4u_larb_accessible(i)) {
				/*
				 * Mapping is safe; register access is not.
				 * Codec-only builds hard-deny every LARB except
				 * 1 (VDEC) and 3 (VENC).
				 */
				M4UMSG("init larb %d base=0x%lx: SKIPPED (not allowed, mask=0x%x)\n",
				       i, gLarbBaseAddr[i], gM4uLarbMask);
				continue;
			}

#if M4U_CODEC_ONLY
			/*
			 * No clock enable and no LARB/DOMN write at init.  The
			 * first m4u_config_port() for this LARB will verify the
			 * CCF clock and the SPM power status, then program the
			 * LARB registers once.  This keeps module load free of
			 * any VDEC/VENC register access.
			 */
			M4UMSG("init larb %d base=0x%lx: codec-only, LARB writes deferred\n",
			       i, gLarbBaseAddr[i]);
			continue;
#else
			if (!m4u_legacy_display_init) {
				M4UMSG("init larb %d: legacy_display_init=0, regs untouched\n", i);
				continue;
			}
			if (larb_clock_on(i, 1)) {
				M4UMSG("init larb %d: clock/gate enable failed, skipping regs\n", i);
				continue;
			}

			/* set mm engine domain to 0 (default value) */
			M4U_WriteReg32(gLarbBaseAddr[i], SMI_LARB_DOMN_0, 0x44444444);
			M4U_WriteReg32(gLarbBaseAddr[i], SMI_LARB_DOMN_1, 0x44444444);
			M4U_WriteReg32(gLarbBaseAddr[i], SMI_LARB_DOMN_2, 0x44444444);
			M4U_WriteReg32(gLarbBaseAddr[i], SMI_LARB_DOMN_3, 0x44444444);
			larb_clock_off(i, 1);

			M4UINFO("init larb %d, 0x%lx\n", i, gLarbBaseAddr[i]);
#endif
		}

		if (!m4u_legacy_display_init) {
			M4UMSG("InfraConfig 0x70C write skipped (legacy_display_init=0)\n");
		} else {
			node = of_find_compatible_node(NULL, NULL, "mediatek,mt6797-infracfg");
			if (!node)
				node = of_find_compatible_node(NULL, NULL, "mediatek,infracfg_ao");
			if (node)
				InfraConfigBaseAddr = (unsigned long)of_iomap(node, 0);
			else
				InfraConfigBaseAddr = 0;

			if (InfraConfigBaseAddr) {
				m4uHw_set_field_by_mask(InfraConfigBaseAddr, 0x70C, F_BIT_SET(9),
							F_BIT_SET(9));
				regval = M4U_ReadReg32(InfraConfigBaseAddr, 0x70C);
				M4UMSG("InfraConfig: enable mmu_idle 0x%x\n", regval);
			} else {
				M4UMSG("InfraConfig: infracfg_ao not mapped, mmu_idle not set\n");
			}
		}
	}
	/* ========================================= */
	/* perisys init */
	/* ========================================= */
	if (1 == m4u_id) {
		struct device_node *node = NULL;

		node = of_find_compatible_node(NULL, NULL, "mediatek,pericfg");
		gPericfgBaseAddr = (unsigned long)of_iomap(node, 0);

		M4UINFO("gPericfgBaseAddr: 0x%lx\n", gPericfgBaseAddr);
	}
	/* ============================================= */
	/* m4u registers */
	/* ============================================= */
	M4UMSG("m4u hw init id = %d, base address: 0x%lx, pgd_pa: 0x%x\n", m4u_id,
		gM4UBaseAddr[m4u_id], (unsigned int)m4u_domain->pgd_pa);

	{
		M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMUg_PT_BASE,
			       (unsigned int)m4u_domain->pgd_pa);
		M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMUg_PT_BASE_SEC,
			       (unsigned int)m4u_domain->pgd_pa);

		regval = M4U_ReadReg32(gM4UBaseAddr[m4u_id], REG_MMU_CTRL_REG);

		if (0 == m4u_id) {	/* mm_iommu */
			regval = regval | F_MMU_CTRL_PFH_DIS(0)
				 | F_MMU_CTRL_MONITOR_EN(0)
				 | F_MMU_CTRL_MONITOR_CLR(0)
				 | F_MMU_CTRL_TF_PROTECT_SEL(2)
				 | F_MMU_CTRL_INT_HANG_EN(0);
		}

		M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_CTRL_REG, regval);

		M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_MMU_COHERENCE_EN, 0x3);
		M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_MMU_TABLE_WALK_DIS, 0);

		/* enable all interrupts */
		m4u_enable_intr(m4u_id);

		/* set translation fault proctection buffer address */
		if (!gM4U_4G_DRAM_Mode) {
			M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_IVRP_PADDR,
				       (unsigned int)F_MMU_IVRP_PA_SET(ProtectPA));
		} else {
			M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_IVRP_PADDR,
				       (unsigned int)F_MMU_IVRP_4G_DRAM_PA_SET(ProtectPA));
		}

		/* enable DCM */
		M4U_WriteReg32(gM4UBaseAddr[m4u_id], REG_MMU_DCM_DIS, 0);

		m4u_invalid_tlb_all(m4u_id);
	}

	/* special settings for mmu0 (multimedia iommu) */
	if (0 == m4u_id) {
		unsigned long m4u_base = gM4UBaseAddr[0];
		/* 2 disable in-order-write */
		M4U_WriteReg32(m4u_base, REG_MMU_IN_ORDER_WR_EN, 0);

		/* 3 non-standard AXI mode */
		M4U_WriteReg32(m4u_base, REG_MMU_STANDARD_AXI_MODE, 0);
		/* 4 write command throttling mode */
		m4uHw_set_field_by_mask(m4u_base, REG_MMU_WR_LEN, F_BIT_SET(5), 0);
	}

	return 0;
}

int m4u_domain_init(struct m4u_device *m4u_dev, void *priv_reserve)
{
	M4UINFO("m4u_domain_init\n");

	memset(&gM4uDomain, 0, sizeof(gM4uDomain));
	gM4uDomain.pgsize_bitmap = M4U_PGSIZES;
	mutex_init(&gM4uDomain.pgtable_mutex);

	m4u_pgtable_init(m4u_dev, &gM4uDomain);

	m4u_mvaGraph_init(priv_reserve);

	return 0;
}

int m4u_reset(int m4u_id)
{
	m4u_invalid_tlb_all(m4u_id);
	m4u_clear_intr(m4u_id);

	return 0;
}

int m4u_hw_init(struct m4u_device *m4u_dev, int m4u_id)
{
	unsigned long pProtectVA;
	phys_addr_t ProtectPA;

#if !defined(CONFIG_MTK_CLKMGR)
	int i;

#if M4U_CODEC_ONLY
	if (gM4uLarbMask & ~0x0A) {
		M4UMSG("larb_mask=0x%x clamped to 0x0A (codec-only: larb1/larb3)\n",
		       gM4uLarbMask);
		gM4uLarbMask &= 0x0A;
	}
#endif

	/*
	 * Best-effort CCF acquisition.  On the old hybrid DT the m4u clock
	 * provider nodes have no driver; after the p21 DTS the vdecsys/vencsys
	 * nodes carry the mainline compatibles and these resolve.  The mmsys
	 * provider still has no OF match in this kernel, so MM_SMI_COMMON is
	 * expected to remain NULL and is left to the running display stack.
	 */
	for (i = MM_SMI_COMMON; i < SMI_CLK_NUM; i++) {
		struct clk *c = devm_clk_get(m4u_dev->pDev[m4u_id], smi_clk_name[i]);

		if (IS_ERR(c)) {
			gM4uDev->smi_clk[i] = NULL;
			M4UINFO("clk %s unavailable (%ld)\n",
				smi_clk_name[i], PTR_ERR(c));
		} else {
			gM4uDev->smi_clk[i] = c;
			M4UMSG("clk %s resolved via CCF\n", smi_clk_name[i]);
		}
	}

	if (!gMmsysBase) {
		struct device_node *mnode;

		mnode = of_find_compatible_node(NULL, NULL, "mediatek,mmsys_config");
		if (mnode)
			gMmsysBase = of_iomap(mnode, 0);
		if (!gMmsysBase)
			M4UINFO("mmsys_config not mapped\n");
	}

	/* read-only VDEC/VENC power-status source */
	m4u_spm_init();

	smi_common_clock_on();
	if (!gM4uDev->smi_clk[MM_SMI_COMMON] && !m4u_legacy_display_init)
		M4UMSG("SMI_COMMON: no CCF provider; direct mmsys gate disabled (display keeps it on)\n");
#endif

#ifdef M4U_4GBDRAM
	/*
	 * 3.18 used enable_4G() from mt-plat/mt_lpae.h.  That helper is gone
	 * and this port only supports <=4G DRAM (32-bit page-table output).
	 * The p21 unit has 1.6 GiB, so this is 0 in practice.
	 */
	gM4U_4G_DRAM_Mode = 0;
#endif
	M4UMSG("4G DRAM Mode is: %d\n", gM4U_4G_DRAM_Mode);

	gM4UBaseAddr[m4u_id] = m4u_dev->m4u_base[m4u_id];

	/* sanity: the M4U register block must be clocked by the bootloader */
	{
		unsigned int ctrl = M4U_ReadReg32(gM4UBaseAddr[m4u_id], REG_MMU_CTRL_REG);

		M4UMSG("m4u ctrl readback: 0x%x\n", ctrl);
		if (ctrl == 0xffffffff)
			M4UMSG("warning: m4u register block reads 0xffffffff (clock/power?)\n");
	}

	pM4UProtectVA_raw = kmalloc(TF_PROTECT_BUFFER_SIZE * 2, GFP_KERNEL | __GFP_ZERO);
	if (!pM4UProtectVA_raw) {
		M4UMSG("Physical memory not available.\n");
		return -ENOMEM;
	}
	/*
	 * 6.6 fix: the vendor rounded *down*, which can point before the
	 * allocation.  Round up inside the 2x-sized buffer instead.
	 */
	pProtectVA = ((unsigned long)pM4UProtectVA_raw + (TF_PROTECT_BUFFER_SIZE - 1)) &
		     (~(TF_PROTECT_BUFFER_SIZE - 1));
	ProtectPA = virt_to_phys((void *)pProtectVA);
	if (ProtectPA & (TF_PROTECT_BUFFER_SIZE - 1)) {
		M4UMSG("protect buffer (0x%lx) not align.\n", (unsigned long)ProtectPA);
		kfree(pM4UProtectVA_raw);
		pM4UProtectVA_raw = NULL;
		return -ENOMEM;
	}

	M4UMSG("protect memory va=0x%lx, pa=0x%lx.\n", pProtectVA, (unsigned long)ProtectPA);

	/* M4U only sees 32 bits of physical address in this configuration */
	if (ProtectPA + TF_PROTECT_BUFFER_SIZE > 0x100000000ULL) {
		M4UMSG("protect buffer above 4G (0x%llx), refusing\n",
		       (unsigned long long)ProtectPA);
		kfree(pM4UProtectVA_raw);
		pM4UProtectVA_raw = NULL;
		return -ENOMEM;
	}

	pM4URegBackUp = kmalloc(M4U_REG_BACKUP_SIZE, GFP_KERNEL | __GFP_ZERO);
	if (pM4URegBackUp == NULL) {
		M4UMSG("Physical memory not available size=%d.\n", (int)M4U_REG_BACKUP_SIZE);
		kfree(pM4UProtectVA_raw);
		pM4UProtectVA_raw = NULL;
		return -ENOMEM;
	}

	spin_lock_init(&gM4u_reg_lock);

	m4u_reg_init(&gM4uDomain, ProtectPA, m4u_id);

#if M4U_CODEC_ONLY
	/*
	 * Codec-only builds never request the fault IRQ: the DT trigger type
	 * (8/level-low) cannot be programmed on the GIC, and forcing LEVEL_HIGH
	 * caused an un-clearable interrupt storm on p21.  The request_irq()
	 * call is compiled out entirely so no module parameter can enable it.
	 */
	M4UMSG("M4U irq %u left masked (codec-only build, no request_irq)\n",
	       m4u_dev->irq_num[m4u_id]);
	m4u_intr_modify_all(0);
	gM4uIrqRequested = false;
#else
	if (!m4u_irq_enable) {
		M4UMSG("M4U irq %u left masked (irq_enable=0)\n",
		       m4u_dev->irq_num[m4u_id]);
		m4u_intr_modify_all(0);
		gM4uIrqRequested = false;
	} else if (request_irq(m4u_dev->irq_num[m4u_id], MTK_M4U_isr,
			       IRQF_TRIGGER_FALLING, "m4u",
			       m4u_dev->pDev[m4u_id])) {
		M4UERR("request M4U%d IRQ line failed (irq=%u)\n",
		       m4u_id, m4u_dev->irq_num[m4u_id]);
		m4u_intr_modify_all(0);
		gM4uIrqRequested = false;
		kfree(pM4URegBackUp);
		pM4URegBackUp = NULL;
		kfree(pM4UProtectVA_raw);
		pM4UProtectVA_raw = NULL;
		return -ENODEV;
	} else {
		gM4uIrqRequested = true;
	}
#endif

	M4UINFO("request_irq, irq_num=%d\n", m4u_dev->irq_num[m4u_id]);

	m4u_isr_pause_timer_init();

	m4u_monitor_start(m4u_id);

	mau_start_monitor(0, 0, 0, 1, 1, 0, 0, 0x0, 0xfffff, 0xffffffff, 0xffffffff);
	mau_start_monitor(0, 0, 1, 0, 1, 0, 0, 0x0, 0xfffff, 0xffffffff, 0xffffffff);
	/* mau_start_monitor(0, 0, 1, 1, 1, 0, 0, 0x0, 0x1000, 0xffffffff, 0xffffffff); */
	/* mau_start_monitor(0, 0, 2, 0, 0, 0, 0, 0x0, 0x1000, 0xffffffff, 0xffffffff); */

	/* config MDP related port default use M4U (legacy display opt-in only) */

	if (0 == m4u_id && m4u_legacy_display_init) {
		M4U_PORT_STRUCT port;
		port.Direction = 0;
		port.Distance = 1;
		port.domain = 0;
		port.Security = 0;
		port.Virtuality = 1;

		port.ePortID = M4U_PORT_MDP_RDMA0;
		m4u_config_port(&port);

		port.ePortID = M4U_PORT_MDP_WDMA0;
		m4u_config_port(&port);

		port.ePortID = M4U_PORT_MDP_WROT0;
		m4u_config_port(&port);

		port.ePortID = M4U_PORT_MDP_RDMA1;
		m4u_config_port(&port);

		port.ePortID = M4U_PORT_MDP_WROT1;
		m4u_config_port(&port);

	} else if (0 == m4u_id) {
		M4UMSG("MDP port MMU_EN programming skipped (legacy_display_init=0)\n");
	}

	return 0;
}

int m4u_hw_deinit(struct m4u_device *m4u_dev, int m4u_id)
{
	/*
	 * Do not turn off any SMI/MMSYS gate here: they are shared with the
	 * display controller, which does not participate in CCF refcounting.
	 * The vendor's smi_larb_clock_unprepare() only undid unprepare, and
	 * there is nothing to undo in 6.6 (clocks are enabled/disabled per
	 * config_port via clk_prepare_enable/clk_disable_unprepare, and the
	 * direct mmsys gates are deliberately left on).
	 */
#if !M4U_CODEC_ONLY
	if (gM4uIrqRequested) {
		free_irq(m4u_dev->irq_num[m4u_id], m4u_dev->pDev[m4u_id]);
		gM4uIrqRequested = false;
	}
#endif

	kfree(pM4URegBackUp);
	pM4URegBackUp = NULL;
	kfree(pM4UProtectVA_raw);
	pM4UProtectVA_raw = NULL;

	return 0;
}

int m4u_dump_reg_for_smi_hang_issue(void)
{
	/*NOTES: m4u_monitor_start() must be called before using m4u */
	/*please check m4u_hw_init() to ensure that */

	M4UMSG("====== dump m4u reg start =======>\n");

	if (0 == gM4UBaseAddr[0]) {
		M4UMSG("gM4UBaseAddr[0] is NULL\n");
		return 0;
	}
	M4UMSG("0x44 = 0x%x\n", M4U_ReadReg32(gM4UBaseAddr[0], 0x44));

	m4u_print_perf_counter(0, 0, "m4u");
	m4u_dump_rs_info(0, 0);

	return 0;
}

int m4u_display_fake_engine_test(unsigned long ulFakeReadAddr, unsigned long ulFakeWriteAddr)
{

	int wr_pat;
	int retry_cnt = 500;
	unsigned long MMconfigBaseAddr;
	struct device_node *node = NULL;

	M4UMSG("====== m4u_display_fake_engine_test start =======>\n");

	node = of_find_compatible_node(NULL, NULL, "mediatek,mmsys_config");
	if (!node) {
		M4UMSG("m4u_display_fake_engine_test: mmsys_config node missing\n");
		return -ENODEV;
	}
	MMconfigBaseAddr = (unsigned long)of_iomap(node, 0);
	if (!MMconfigBaseAddr) {
		M4UMSG("m4u_display_fake_engine_test: mmsys_config not mapped\n");
		return -ENODEV;
	}
	M4UINFO("MMSYS_CONFIG: 0x%lx\n", MMconfigBaseAddr);

	M4U_WriteReg32(MMconfigBaseAddr, MMSYS_CG_CLR0, (1 << 14) | 3);

	for (wr_pat = 0; wr_pat < 1; wr_pat++) {	/* max wr_pat = 7 */
		M4UINFO("Write Pattern = %d\n", wr_pat);
		M4U_WriteReg32(MMconfigBaseAddr, DISP_FAKE_ENG_RD_ADDR, ulFakeReadAddr);
		M4U_WriteReg32(MMconfigBaseAddr, DISP_FAKE_ENG_WR_ADDR, ulFakeWriteAddr);
		M4U_WriteReg32(MMconfigBaseAddr, DISP_FAKE_ENG_CON0,
			       ((wr_pat << 20) | DISP_FAKE_ENG_TEST_LEN));
		M4U_WriteReg32(MMconfigBaseAddr, DISP_FAKE_ENG_EN, 0x1);
		M4U_WriteReg32(MMconfigBaseAddr, DISP_FAKE_ENG_EN, 0x3);
		while (M4U_ReadReg32(MMconfigBaseAddr, DISP_FAKE_ENG_STATE) & 0x1) {
			if (retry_cnt == 0)
				M4UERR("Wait DISP_FAKE_ENG idle timeout!!\n");

			retry_cnt--;
		}
		M4U_WriteReg32(MMconfigBaseAddr, DISP_FAKE_ENG_EN, 0x1);
		/* check_ans(wr_pat) */
		M4U_WriteReg32(MMconfigBaseAddr, DISP_FAKE_ENG_RST, 0x1);
		M4U_WriteReg32(MMconfigBaseAddr, DISP_FAKE_ENG_RST, 0x0);
	}
	return 0;
}

