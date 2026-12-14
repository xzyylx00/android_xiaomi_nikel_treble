/* SPDX-License-Identifier: GPL-2.0 */
/*
 * 6.6 compatibility shims for the MT6797 M4U 2.0 vendor driver.
 *
 * Copyright (C) 2015 MediaTek Inc.
 * Copyright (C) 2026 The nikel-gki project
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * The 3.18 tree used MediaTek's AEE, MMProfile, mt-plat and arm32 cache
 * helpers.  None of them exist for an arm64 6.6 out-of-tree module, so this
 * header provides the small pieces the driver actually needs.  Nothing here
 * changes the userspace-visible ABI.
 */

#ifndef __M4U_COMPAT_H__
#define __M4U_COMPAT_H__

#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/seq_file.h>
#include <asm/cacheflush.h>
#include <asm/barrier.h>

/*
 * AEE (Android Exception Engine) is not part of this kernel.  The vendor
 * driver only used it to decorate diagnostics, so map it to printk.  The
 * CRDISPATCH_KEY strings in the original messages are kept byte-for-byte by
 * the call sites.
 */
#define DB_OPT_MMPROFILE_BUFFER	0
#define DB_OPT_DUMP_DISPLAY	0

#define aee_kernel_exception(module, fmt, args...) \
	pr_err("[AEE/%s] " fmt, module, ##args)

#define aee_kernel_warning_api(file, line, opt, name, fmt, args...) \
	pr_err("%s:%d: %s: " fmt, file, line, name, ##args)

/* arm64 has no show_pte(); keep call sites compiling and quiet. */
static inline void m4u_show_pte(struct mm_struct *mm, unsigned long addr)
{
	pr_debug("[M4U] pte dump for va=0x%lx unavailable on arm64\n", addr);
}
#define show_pte(mm, addr) m4u_show_pte((mm), (addr))

/*
 * Coherent/outer-cache maintenance.  MT6797 has no outer cache and the M4U
 * block is programmed with MMU_COHERENCE_EN=3, so the arm32 outer_* hooks
 * are no-ops.  Range maintenance is done through the DMA API in m4u.c.
 */
#define outer_clean_all(...)	do { } while (0)
#define outer_flush_all(...)	do { } while (0)
#define outer_clean_range(...)	do { } while (0)
#define outer_inv_range(...)	do { } while (0)
#define outer_flush_range(...)	do { } while (0)

/* arm32 full-cache flush helper; no arm64 equivalent worth using here. */
static inline void m4u_smp_inner_dcache_flush_all(void) { }
#define smp_inner_dcache_flush_all() m4u_smp_inner_dcache_flush_all()

/*
 * Page-table updates are cacheable kernel memory.  arm64 exports
 * caches_clean_inval_pou() to modules (arch/arm64/mm/flush.c), so use it
 * instead of the arm32 dmac_flush_range().  Clean-then-invalidate is safe
 * for a page table: the dirty line is written back before being dropped.
 */
static inline void m4u_flush_cache_range(const void *start, const void *end)
{
	unsigned long s = (unsigned long)start;
	unsigned long e = (unsigned long)end;

	if (e <= s)
		return;
	caches_clean_inval_pou(s, e);
	dsb(sy);
}

#define dmac_flush_range(start, end) \
	m4u_flush_cache_range((const void *)(start), (const void *)(end))

/* 3.18 arm64 mt-plat helper (mt_reg_sync_writel) is a writel + dsb. */
static inline void m4u_reg_sync_writel(unsigned int val, void *addr)
{
	writel(val, (void __iomem *)addr);
	dsb(sy);
}

/* The 3.18 arm32 APIS baked PHYS_MASK into page-table walks. */
#ifndef PHYS_MASK
#define PHYS_MASK	(~((phys_addr_t)0))
#endif

#endif /* __M4U_COMPAT_H__ */
