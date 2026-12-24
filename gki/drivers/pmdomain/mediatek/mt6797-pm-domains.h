/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef __SOC_MEDIATEK_MT6797_PM_DOMAINS_H
#define __SOC_MEDIATEK_MT6797_PM_DOMAINS_H

#include "mtk-pm-domains.h"
#include <dt-bindings/power/mt6797-power.h>

#define MT6797_SPM_POWERON_CONFIG_EN	0x000
#define MT6797_SPM_POWERON_CONFIG	0x0b160001
#define MT6797_SPM_PWR_STATUS		0x180
#define MT6797_SPM_PWR_STATUS_2ND	0x184
#define MT6797_SPM_MFG_ASYNC_PWR_CON	0x334
#define MT6797_SPM_MFG_PWR_CON		0x338
#define MT6797_SPM_MFG_SRAM_CON		0x33c
#define MT6797_SPM_MFG_CORE_PWR_CON(n)	(0x340 + 4 * (n))

#define MT6797_PWR_STATUS_MFG_ASYNC	BIT(13)
#define MT6797_PWR_STATUS_MFG		BIT(12)
#define MT6797_PWR_STATUS_MFG_CORE(n)	BIT(11 - (n))

/* MFG_SRAM_CON (0x33c) bits, vendor clk-mt6797-pg.c:237-238. */
#define MT6797_MFG_SRAM_PDN_BITS	GENMASK(1, 0)
#define MT6797_MFG_SRAM_PDN_ACK_BITS	GENMASK(17, 16)
#define MT6797_MFG_CORE_SRAM_PDN_ACK_BITS	GENMASK(23, 20)

/*
 * Bring-up diagnostics: the MT6351 BUCK_VGPU rail and the in-SoC GPU LDO
 * bank.  The GPU core rail on nikel is the *external* FAN53555 buck
 * (vendor mt_gpufreq.c:111 "VGPU_SET_BY_EXTIC", programmed over I2C7/0x60);
 * MT6351 BUCK_VGPU is a separate always-on 1.21875 V rail
 * (vendor mt6797.dtsi:437-445) that does not feed the MFG power switch.
 * These registers let the MFG power-on failure say which of the two rails
 * is actually alive on a unit we cannot touch.
 */
#define MT6797_MT6351_VGPU_CON0		0x0614
#define MT6797_MT6351_VGPU_CON2		0x0618
#define MT6797_MT6351_VGPU_VOSEL	0x061c
#define MT6797_MT6351_VGPU_VOSEL_ON	0x061e

#define MT6797_INFRACFG_GPULDO_EN	0xfbc
#define MT6797_INFRACFG_GPULDO_VOSEL_0_3	0xfc0
#define MT6797_INFRACFG_GPULDO_VOSEL_4_7	0xfc4
#define MT6797_INFRACFG_GPULDO_VOSEL_8	0xfc8

/*
 * The GPU platform code owns the MFG bus protection: it releases it only
 * after the cores and the GPU clock are up.  Keep the domains themselves
 * free of bus-protect steps.
 */
#define MT6797_MFG_CORE_DOMAIN(n) \
	[MT6797_POWER_DOMAIN_MFG_CORE##n] = { \
		.name = "mfg_core" #n, \
		.sta_mask = MT6797_PWR_STATUS_MFG_CORE(n), \
		.ctl_offs = MT6797_SPM_MFG_CORE_PWR_CON(n), \
		.pwr_sta_offs = MT6797_SPM_PWR_STATUS, \
		.pwr_sta2nd_offs = MT6797_SPM_PWR_STATUS_2ND, \
		.sram_pdn_bits = BIT(8), \
		.sram_pdn_ack_bits = BIT(20 + (n)), \
		.sram_ack_offs = MT6797_SPM_MFG_SRAM_CON, \
		.spm_poweron_config = MT6797_SPM_POWERON_CONFIG, \
		.caps = MTK_SCPD_KEEP_DEFAULT_OFF, \
	}

static const struct scpsys_domain_data scpsys_domain_data_mt6797[] = {
	/*
	 * VDEC / VENC (3.18 mtk-scpsys values).  MM (bit 3) is left on by the
	 * display stack for the whole runtime, so these are deliberately not
	 * modelled as its subdomains: registering MM here would let genpd
	 * power it off at late init and kill the display.  The domains are
	 * only registered when the DT has power-domain@0/@1 children, so this
	 * data is inert until the codec DT change lands.
	 */
	[MT6797_POWER_DOMAIN_VDEC] = {
		.name = "vdec",
		.sta_mask = BIT(7),
		.ctl_offs = 0x300,
		.pwr_sta_offs = MT6797_SPM_PWR_STATUS,
		.pwr_sta2nd_offs = MT6797_SPM_PWR_STATUS_2ND,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.spm_poweron_config = MT6797_SPM_POWERON_CONFIG,
		.caps = MTK_SCPD_KEEP_DEFAULT_OFF,
	},
	[MT6797_POWER_DOMAIN_VENC] = {
		.name = "venc",
		.sta_mask = BIT(21),
		.ctl_offs = 0x304,
		.pwr_sta_offs = MT6797_SPM_PWR_STATUS,
		.pwr_sta2nd_offs = MT6797_SPM_PWR_STATUS_2ND,
		.sram_pdn_bits = GENMASK(11, 8),
		.sram_pdn_ack_bits = GENMASK(15, 12),
		.spm_poweron_config = MT6797_SPM_POWERON_CONFIG,
		.caps = MTK_SCPD_KEEP_DEFAULT_OFF,
	},
	/* Audio AFE / ADDA power domain (3.18 mtk-scpsys values). */
	[MT6797_POWER_DOMAIN_AUDIO] = {
		.name = "audio",
		.sta_mask = BIT(24),
		.ctl_offs = 0x314,
		.pwr_sta_offs = MT6797_SPM_PWR_STATUS,
		.pwr_sta2nd_offs = MT6797_SPM_PWR_STATUS_2ND,
		.sram_pdn_bits = GENMASK(11, 8),
		.sram_pdn_ack_bits = GENMASK(15, 12),
		.spm_poweron_config = MT6797_SPM_POWERON_CONFIG,
		/* Keep it off until the AFE runtime-PM resumes it. */
		.caps = MTK_SCPD_KEEP_DEFAULT_OFF,
	},
	[MT6797_POWER_DOMAIN_MFG_ASYNC] = {
		.name = "mfg_async",
		.sta_mask = MT6797_PWR_STATUS_MFG_ASYNC,
		.ctl_offs = MT6797_SPM_MFG_ASYNC_PWR_CON,
		.pwr_sta_offs = MT6797_SPM_PWR_STATUS,
		.pwr_sta2nd_offs = MT6797_SPM_PWR_STATUS_2ND,
		.spm_poweron_config = MT6797_SPM_POWERON_CONFIG,
		.caps = MTK_SCPD_KEEP_DEFAULT_OFF,
	},
	/*
	 * MFG owns no regulator and no clock here on purpose.  The VGPU rail
	 * is owned by the GPU platform code (panfrost_mt6797.c power_early),
	 * which brings up the external FAN53555 buck before this domain is
	 * powered (vendor mtk_config_platform.c:269-308 order: GPU LDOs ->
	 * VGPU -> VCG -> mtcmos-mfg-async -> mtcmos-mfg -> cores).  Adding
	 * MTK_SCPD_DOMAIN_SUPPLY here would make the power controller depend
	 * on "mali-supply" and only restore the -EPROBE_DEFER the platform
	 * fallback exists to avoid; MT6351 BUCK_VGPU is a different rail and
	 * cannot substitute for it.
	 */
	[MT6797_POWER_DOMAIN_MFG] = {
		.name = "mfg",
		.sta_mask = MT6797_PWR_STATUS_MFG,
		.ctl_offs = MT6797_SPM_MFG_PWR_CON,
		.pwr_sta_offs = MT6797_SPM_PWR_STATUS,
		.pwr_sta2nd_offs = MT6797_SPM_PWR_STATUS_2ND,
		.sram_pdn_bits = GENMASK(1, 0),
		.sram_pdn_ack_bits = GENMASK(17, 16),
		.sram_pdn_offs = MT6797_SPM_MFG_SRAM_CON,
		.sram_ack_offs = MT6797_SPM_MFG_SRAM_CON,
		.spm_poweron_config = MT6797_SPM_POWERON_CONFIG,
		.caps = MTK_SCPD_KEEP_DEFAULT_OFF,
	},
	MT6797_MFG_CORE_DOMAIN(0),
	MT6797_MFG_CORE_DOMAIN(1),
	MT6797_MFG_CORE_DOMAIN(2),
	MT6797_MFG_CORE_DOMAIN(3),
};

static const struct scpsys_soc_data mt6797_scpsys_data = {
	.domains_data = scpsys_domain_data_mt6797,
	.num_domains = ARRAY_SIZE(scpsys_domain_data_mt6797),
};

#endif /* __SOC_MEDIATEK_MT6797_PM_DOMAINS_H */
