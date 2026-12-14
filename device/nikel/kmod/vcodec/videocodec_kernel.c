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
 *
 * 6.6 port: the 3.18 implementation walked pgd/pud/pmd/pte by hand and used
 * PHYS_MASK, both of which changed.  A 32-bit userspace address range on
 * arm64 covers normal anon/shmem pages as well as VM_PFNMAP mappings (the
 * buffers exported by /dev/Vcodec are remap_pfn_range()'d), so both cases
 * are handled here.  The exported symbol name and semantics (VA -> PA or 0)
 * are unchanged.
 */

#include <linux/uaccess.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/platform_device.h>
#include <linux/cdev.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/sched.h>
#include <linux/wait.h>
#include <linux/spinlock.h>
#include <linux/delay.h>
#include <linux/mm.h>
#include <linux/vmalloc.h>
#include <linux/dma-mapping.h>
#include <linux/slab.h>
#include <linux/timer.h>
#include <linux/cache.h>

#ifdef pr_fmt
#undef pr_fmt
#endif
#define pr_fmt(fmt) "[" KBUILD_MODNAME "]" fmt

#define MODULE_MFV_LOGE(...) pr_err(__VA_ARGS__)

unsigned long pmem_user_v2p_video(unsigned long va)
{
	struct vm_area_struct *vma;
	unsigned long pa = 0, pfn = 0;
	struct page *page = NULL;
	int got;

	if (!current) {
		MODULE_MFV_LOGE("[ERROR] pmem_user_v2p_video, current is NULL!\n");
		return 0;
	}

	if (!current->mm) {
		MODULE_MFV_LOGE("[ERROR] pmem_user_v2p_video, current->mm is NULL! tgid=0x%x, name=%s\n",
				current->tgid, current->comm);
		return 0;
	}

	mmap_read_lock(current->mm);
	vma = find_vma(current->mm, va);
	if (!vma || va < vma->vm_start) {
		mmap_read_unlock(current->mm);
		MODULE_MFV_LOGE("[ERROR] pmem_user_v2p(), va=0x%lx, no vma!\n", va);
		return 0;
	}

	if (vma->vm_flags & (VM_IO | VM_PFNMAP)) {
		if (follow_pfn(vma, va, &pfn)) {
			mmap_read_unlock(current->mm);
			MODULE_MFV_LOGE("[ERROR] pmem_user_v2p(), va=0x%lx, follow_pfn failed!\n", va);
			return 0;
		}
		pa = (pfn << PAGE_SHIFT) | (va & ~PAGE_MASK);
		mmap_read_unlock(current->mm);
		return pa;
	}
	mmap_read_unlock(current->mm);

	/* Normal page: pin it just long enough to read page_to_phys(). */
	got = pin_user_pages_fast(va & PAGE_MASK, 1, 0, &page);
	if (got == 1 && page) {
		pa = page_to_phys(page) | (va & ~PAGE_MASK);
		unpin_user_page(page);
		return pa;
	}

	MODULE_MFV_LOGE("[ERROR] pmem_user_v2p(), va=0x%lx, pin failed (%d)!\n", va, got);
	return 0;
}
EXPORT_SYMBOL(pmem_user_v2p_video);
