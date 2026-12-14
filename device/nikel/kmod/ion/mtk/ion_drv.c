/*
 * drivers/gpu/tegra/tegra_ion.c
 *
 * Copyright (C) 2011 Google, Inc.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */

#include <linux/uaccess.h>
#include <linux/err.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <asm/cacheflush.h>
#include <linux/mm.h>
#include <linux/dma-mapping.h>
#include <linux/err.h>
#include <linux/export.h>
#include <mmprofile.h>
#include <linux/vmalloc.h>
#include "ion_profile.h"
#include <linux/debugfs.h>
#include "ion_priv.h"
#include "ion_drv_priv.h"
#include "mtk/mtk_ion.h"
#include "mtk/ion_drv.h"

#define ION_FUNC_ENTER  /* MMProfileLogMetaString(MMP_ION_DEBUG, MMProfileFlagStart, __func__); */
#define ION_FUNC_LEAVE  /* MMProfileLogMetaString(MMP_ION_DEBUG, MMProfileFlagEnd, __func__); */
/* #pragma GCC optimize ("O0") */

/*
 * The 3.18 MTK driver kept the device pointer in a global and exported it so
 * the M4U/display/vcodec kernel drivers could call ion_kernel_ioctl().
 * 6.6 port: kept, the symbol is exported from nikel_ion.ko.
 */
struct ion_device *g_ion_device;
EXPORT_SYMBOL(g_ion_device);

#define __ION_CACHE_SYNC_USER_VA_EN__

/*
 * 6.6 port of the cache/DMA maintenance helpers.
 *
 * The 3.18 code used the ARM32-only MTK wrappers dmac_map_area(),
 * dmac_unmap_area() and dmac_flush_range() (__dma_map_area and friends) and
 * mmapped one page at a time into a private vmalloc area with
 * get_vm_area()/map_vm_area() -- none of which exist (or are exported to
 * modules) on arm64 6.6.
 *
 * arm64's dcache is PIPT, so a clean+invalidate done through any kernel VA of
 * the page is sufficient for the clean / flush / invalidate requests.  The
 * only exported primitive that does that is dcache_clean_inval_poc(); using
 * it for all three request types merely over-flushes, which is always safe.
 */
static int __ion_cache_sync_kernel(unsigned long start, size_t size,
		ION_CACHE_SYNC_TYPE sync_type)
{
	unsigned long end;

	if (!start || !size)
		return 0;

	end = start + size;
	if (end < start)
		return -EINVAL;

	dcache_clean_inval_poc(start, end);

	return 0;
}

/* Kept for source compatibility with ion_drv_priv.h / ion_history.c. */
void smp_inner_dcache_flush_all(void)
{
	ion_cache_flush_all_buffers();
}

static long ion_sys_cache_sync(struct ion_client *client,
		ion_sys_cache_sync_param_t *pParam, int from_kernel)
{
	struct ion_handle *kernel_handle;
	long ret = 0;

	ION_FUNC_ENTER;

	if (pParam->sync_type < ION_CACHE_CLEAN_ALL) {
		kernel_handle = ion_drv_get_handle(client, pParam->handle,
				pParam->kernel_handle, from_kernel == 1);
		if (IS_ERR(kernel_handle)) {
			pr_err("ion cache sync fail!\n");
			return -EINVAL;
		}

#ifdef __ION_CACHE_SYNC_USER_VA_EN__
		if (pParam->sync_type < ION_CACHE_CLEAN_BY_RANGE_USE_VA)
#endif
		{
			struct ion_buffer *buffer = kernel_handle->buffer;
			void *va;

			if (!buffer->heap->ops->map_kernel) {
				ret = -ENODEV;
				goto out;
			}

			/*
			 * 3.18 walked buffer->sg_table page by page and mapped
			 * each page into a scratch vmalloc area.  The buffer's
			 * kernel vmap covers exactly the same physical pages, so
			 * sync through it directly.
			 */
			va = ion_map_kernel(client, kernel_handle);
			if (IS_ERR(va)) {
				ret = PTR_ERR(va);
				goto out;
			}
			ret = __ion_cache_sync_kernel((unsigned long)va,
					buffer->size, pParam->sync_type);
			ion_unmap_kernel(client, kernel_handle);
		} else {
			ret = __ion_cache_sync_kernel((unsigned long)pParam->va,
					pParam->size, pParam->sync_type);
		}
out:
		ion_drv_put_kernel_handle(kernel_handle);
	} else {
		/* All cache operation */
		if (pParam->sync_type == ION_CACHE_CLEAN_ALL) {
			MMProfileLogEx(ION_MMP_Events[PROFILE_DMA_CLEAN_ALL], MMProfileFlagStart, 1, 1);
			ion_cache_flush_all_buffers();
			MMProfileLogEx(ION_MMP_Events[PROFILE_DMA_CLEAN_ALL], MMProfileFlagEnd, 1, 1);
		} else if (pParam->sync_type == ION_CACHE_INVALID_ALL) {
			MMProfileLogEx(ION_MMP_Events[PROFILE_DMA_INVALID_ALL], MMProfileFlagStart, 1, 1);
			ion_cache_flush_all_buffers();
			MMProfileLogEx(ION_MMP_Events[PROFILE_DMA_INVALID_ALL], MMProfileFlagEnd, 1, 1);
		} else if (pParam->sync_type == ION_CACHE_FLUSH_ALL) {
			MMProfileLogEx(ION_MMP_Events[PROFILE_DMA_FLUSH_ALL], MMProfileFlagStart, 1, 1);
			ion_cache_flush_all_buffers();
			MMProfileLogEx(ION_MMP_Events[PROFILE_DMA_FLUSH_ALL], MMProfileFlagEnd, 1, 1);
		}
	}
	ION_FUNC_LEAVE;
	return ret;
}

int ion_sys_copy_client_name(const char *src, char *dst)
{
	int i;

	for (i = 0; i < ION_MM_DBG_NAME_LEN - 1; i++)
		dst[i] = src[i];

	dst[ION_MM_DBG_NAME_LEN - 1] = '\0';

	return 0;
}

void ion_dma_map_area_va(void *start, size_t size, ION_DMA_DIR dir)
{
	unsigned long addr = (unsigned long)start;

	if (!start || !size)
		return;

	dcache_clean_inval_poc(addr, addr + size);
}

void ion_dma_unmap_area_va(void *start, size_t size, ION_DMA_DIR dir)
{
	ion_dma_map_area_va(start, size, dir);
}

long ion_dma_op(struct ion_client *client, ion_sys_dma_param_t *pParam, int from_kernel)
{
	struct ion_handle *kernel_handle;
	struct ion_buffer *buffer;
	void *va;
	long ret = 0;

	kernel_handle = ion_drv_get_handle(client, pParam->handle,
					   pParam->kernel_handle, from_kernel == 1);
	if (IS_ERR(kernel_handle)) {
		pr_err("ion dma op fail!\n");
		return -EINVAL;
	}

	buffer = kernel_handle->buffer;

	if (!buffer->heap->ops->map_kernel) {
		ret = -ENODEV;
		goto out;
	}

	va = ion_map_kernel(client, kernel_handle);
	if (IS_ERR(va)) {
		ret = PTR_ERR(va);
		goto out;
	}

	if (pParam->dma_type == ION_DMA_MAP_AREA)
		ion_dma_map_area_va(va, buffer->size, pParam->dma_dir);
	else
		ion_dma_unmap_area_va(va, buffer->size, pParam->dma_dir);

	ion_unmap_kernel(client, kernel_handle);
out:
	ion_drv_put_kernel_handle(kernel_handle);

	return ret;
}

void ion_cache_flush_all(void)
{
	MMProfileLogEx(ION_MMP_Events[PROFILE_DMA_FLUSH_ALL], MMProfileFlagStart, 1, 1);
	ion_cache_flush_all_buffers();
	MMProfileLogEx(ION_MMP_Events[PROFILE_DMA_FLUSH_ALL], MMProfileFlagEnd, 1, 1);
}

static long ion_sys_dma_op(struct ion_client *client, ion_sys_dma_param_t *pParam, int from_kernel)
{
	long ret = 0;

	switch (pParam->dma_type) {
	case ION_DMA_MAP_AREA:
	case ION_DMA_UNMAP_AREA:
		ret = ion_dma_op(client, pParam, from_kernel);
		break;
	case ION_DMA_MAP_AREA_VA:
	case ION_DMA_UNMAP_AREA_VA:
		ion_dma_map_area_va(pParam->va, (size_t) pParam->size, pParam->dma_dir);
		break;
	case ION_DMA_CACHE_FLUSH_ALL:
		ion_cache_flush_all();
		break;
	default:
		IONMSG("[ion_dbg][ion_sys_dma_op]: Error. Invalid command.\n");
		ret = -EFAULT;
		break;
	}
	return ret;
}

static long ion_sys_ioctl(struct ion_client *client, unsigned int cmd,
		unsigned long arg, int from_kernel) {
	ion_sys_data_t Param;
	long ret = 0;
	unsigned long ret_copy = 0;

	ION_FUNC_ENTER;
	if (from_kernel == 1 || from_kernel == 2)
		Param = *(ion_sys_data_t *) arg;
	else
		ret_copy = copy_from_user(&Param, (void __user *)arg, sizeof(ion_sys_data_t));
	(void)ret_copy;

	switch (Param.sys_cmd) {
	case ION_SYS_CACHE_SYNC:
		ret = ion_sys_cache_sync(client, &Param.cache_sync_param, from_kernel);
		break;
	case ION_SYS_GET_PHYS:
	{
		struct ion_handle *kernel_handle;

		kernel_handle = ion_drv_get_handle(client, Param.get_phys_param.handle,
				Param.get_phys_param.kernel_handle, from_kernel == 1);
		if (IS_ERR(kernel_handle)) {
			IONMSG("ion_get_phys fail!\n");
			ret = -EINVAL;
			break;
		}

		if (ion_phys(client, kernel_handle,
				(ion_phys_addr_t *) &(Param.get_phys_param.phy_addr),
				(size_t *)&(Param.get_phys_param.len)) < 0) {
			Param.get_phys_param.phy_addr = 0;
			Param.get_phys_param.len = 0;
			IONMSG("[ion_sys_ioctl]: Error. Cannot get physical address.\n");
			ret = -EFAULT;
		}
		ion_drv_put_kernel_handle(kernel_handle);
	}
	break;
	case ION_SYS_GET_CLIENT:
		Param.get_client_param.client = (unsigned long) client;
		break;
	case ION_SYS_SET_CLIENT_NAME:
		ion_sys_copy_client_name(Param.client_name_param.name, client->dbg_name);
		break;
	case ION_SYS_DMA_OP:
		ion_sys_dma_op(client, &Param.dma_param, from_kernel);
		break;
	case ION_SYS_SET_HANDLE_BACKTRACE: {
#if  ION_RUNTIME_DEBUGGER
		unsigned int i;
		struct ion_handle *kernel_handle;

		kernel_handle = ion_drv_get_handle(client,
				-1, Param.record_param.handle, from_kernel == 1);
		if (IS_ERR(kernel_handle)) {
			IONMSG("ion_set_handle_bt fail!\n");
			ret = -EINVAL;
			break;
		}

		kernel_handle->dbg.pid = (unsigned int) current->pid;
		kernel_handle->dbg.tgid = (unsigned int)current->tgid;
		kernel_handle->dbg.backtrace_num = Param.record_param.backtrace_num;

		for (i = 0; i < Param.record_param.backtrace_num; i++)
			kernel_handle->dbg.backtrace[i] = Param.record_param.backtrace[i];
		ion_drv_put_kernel_handle(kernel_handle);

#endif
	}
		break;
	default:
		IONMSG("[ion_dbg][ion_sys_ioctl]: Error. Invalid command.\n");
		ret = -EFAULT;
		break;
	}
	if (from_kernel == 1 || from_kernel == 2)
		*(ion_sys_data_t *)arg = Param;
	else
		ret_copy = copy_to_user((void __user *)arg, &Param, sizeof(ion_sys_data_t));
	(void)ret_copy;
	ION_FUNC_LEAVE;
	return ret;
}

static long _ion_ioctl(struct ion_client *client, unsigned int cmd,
		unsigned long arg, int from_kernel) {
	long ret = 0;

	ION_FUNC_ENTER;
	switch (cmd) {
	case ION_CMD_SYSTEM:
		ret = ion_sys_ioctl(client, cmd, arg, from_kernel);
		break;
	case ION_CMD_MULTIMEDIA:
		ret = ion_mm_ioctl(client, cmd, arg, from_kernel);
		break;
	}
	ION_FUNC_LEAVE;
	return ret;
}

long ion_kernel_ioctl(struct ion_client *client, unsigned int cmd,
		unsigned long arg) {
	return _ion_ioctl(client, cmd, arg, 1);
}
EXPORT_SYMBOL(ion_kernel_ioctl);

static long ion_custom_ioctl(struct ion_client *client, unsigned int cmd,
		unsigned long arg) {
	return _ion_ioctl(client, cmd, arg, 0);
}

/*
 * 6.6 port: entry point for compat_ion.c.  @arg is a native ion_sys_data /
 * ion_mm_data that was translated from the 32-bit user structure and lives in
 * kernel memory; handle fields are still userspace handle ids (state 2).
 */
long ion_custom_ioctl_kernel(struct ion_client *client, unsigned int cmd,
			     void *arg) {
	return _ion_ioctl(client, cmd, (unsigned long)arg, 2);
}

/*static int debug_profile_get(void *data, u64 *val)
 {
 *val = -1;
 return 0;
 }

 static int debug_profile_set(void *data, u64 val)
 {
 ion_profile_init();
 return 0;
 }


 DEFINE_SIMPLE_ATTRIBUTE(debug_profile_fops, debug_profile_get,
 debug_profile_set, "%llu\n");*/

int ion_drv_create_heap(struct ion_platform_heap *heap_data)
{
	struct ion_heap *heap;

	heap = ion_heap_create(heap_data);
	if (IS_ERR_OR_NULL(heap)) {
		IONMSG("%s: %d heap is err or null.\n", __func__, heap_data->id);
		return heap ? PTR_ERR(heap) : -ENOMEM;
	}
	heap->name = heap_data->name;
	heap->id = heap_data->id;
	ion_device_add_heap(g_ion_device, heap);

	IONMSG("%s: create heap: %s\n", __func__, heap->name);
	return 0;
}

static int ion_drv_probe(struct platform_device *pdev)
{
	int ret, i;
	struct ion_platform_data *pdata = pdev->dev.platform_data;
	unsigned int num_heaps = pdata->nr;

	IONMSG("ion_drv_probe() heap_nr=%d\n", pdata->nr);
	g_ion_device = ion_device_create(ion_custom_ioctl);
	if (IS_ERR_OR_NULL(g_ion_device)) {
		IONMSG("ion_device_create() error! device=%p\n", g_ion_device);
		return g_ion_device ? PTR_ERR(g_ion_device) : -ENOMEM;
	}

	/* create the heaps as specified in the board file */
	for (i = 0; i < num_heaps; i++) {
		struct ion_platform_heap *heap_data = &pdata->heaps[i];

		if (heap_data->type == ION_HEAP_TYPE_CARVEOUT && heap_data->base == 0) {
			/* reserve for carveout heap failed */
			heap_data->size = 0;
			continue;
		}

		ret = ion_drv_create_heap(heap_data);
		if (ret)
			goto err;
	}

	platform_set_drvdata(pdev, g_ion_device);

	/* debugfs_create_file("ion_profile", 0644, g_ion_device->debug_root, NULL, */
	/* &debug_profile_fops); */
	debugfs_create_symlink("ion_mm_heap", g_ion_device->debug_root, "./heaps/ion_mm_heap");

	ion_history_init();

	ion_profile_init();

	return 0;

err:
	ion_device_destroy_heaps(g_ion_device, 1);
	ion_device_destroy(g_ion_device);
	g_ion_device = NULL;
	return ret;

}

int ion_drv_remove(struct platform_device *pdev)
{
	struct ion_device *idev = platform_get_drvdata(pdev);

	ion_device_destroy_heaps(idev, 1);
	ion_device_destroy(idev);
	return 0;
}

static struct ion_platform_heap ion_drv_platform_heaps[] = {
		/*
		 * 6.6 port: the 3.18 MTK table started at SYSTEM_CONTIG.  A
		 * plain SYSTEM heap (id 0, mask 1) is added so that generic
		 * AOSP/GSI libion users, which allocate with
		 * ION_HEAP_SYSTEM_MASK, have a working heap.  Uncached
		 * allocations are expressed with the absence of
		 * ION_FLAG_CACHED, exactly as on 3.18 -- ION has no separate
		 * "system-uncached" heap id.
		 */
		{
				.type = ION_HEAP_TYPE_SYSTEM,
				.id = ION_HEAP_TYPE_SYSTEM,
				.name = "ion_system_heap",
				.base = 0,
				.size = 0,
				.align = 0,
				.priv = NULL,
		},
		{
				.type = ION_HEAP_TYPE_SYSTEM_CONTIG,
				.id = ION_HEAP_TYPE_SYSTEM_CONTIG,
				.name = "ion_system_contig_heap",
				.base = 0,
				.size = 0,
				.align = 0,
				.priv = NULL,
		},
		{
				.type = ION_HEAP_TYPE_MULTIMEDIA,
				.id = ION_HEAP_TYPE_MULTIMEDIA,
				.name = "ion_mm_heap",
				.base = 0,
				.size = 0,
				.align = 0,
				.priv = NULL,
		},
		{
				.type = ION_HEAP_TYPE_MULTIMEDIA_FOR_CAMERA,
				.id = ION_HEAP_TYPE_MULTIMEDIA_FOR_CAMERA,
				.name = "ion_mm_heap_for_camera",
				.base = 0,
				.size = 0,
				.align = 0,
				.priv = NULL,
		},
		/*
		 * 6.6 port: stock gralloc.mt6797 alloc_backend_alloc() picks
		 * heap mask 0x800 (1 << ION_HEAP_TYPE_FB) when
		 * GRALLOC_USAGE_HW_FB (0x1000) is set, and 0x400 otherwise.
		 *
		 * On 3.18 that id was a gen_pool over the framebuffer region
		 * reserved by the display driver (ion_drv_create_FB_heap() with
		 * the FB base).  No 6.6 display driver in this tree provides
		 * that base, so id 11 is served by the multimedia (system page)
		 * allocator instead.  The heap *type* stays MULTIMEDIA so every
		 * priv_virt cast in ion_mm_ioctl()/ion_mm_heap.c remains the
		 * ion_mm_buffer_info one; only the id (and therefore the
		 * GRALLOC_USAGE_HW_FB mask) differs.
		 */
		{
				.type = ION_HEAP_TYPE_MULTIMEDIA,
				.id = ION_HEAP_TYPE_FB,
				.name = "ion_fb_heap",
				.base = 0,
				.size = 0,
				.align = 0,
				.priv = NULL,
		},
		{
				.type = ION_HEAP_TYPE_CARVEOUT,
				.id = ION_HEAP_TYPE_CARVEOUT,
				.name = "ion_carveout_heap",
				.base = 0,
				.size = 0, /* 32*1024*1024, //reserve in /kernel/arch/arm/mm/init.c ion_reserve(); */
				.align = 0x1000, /* this must not be 0. (or ion_reserve will fail) */
				.priv = NULL,
		},
};

struct ion_platform_data ion_drv_platform_data = {

.nr = ARRAY_SIZE(ion_drv_platform_heaps), .heaps = ion_drv_platform_heaps, };

static struct platform_driver ion_driver = {
		.probe = ion_drv_probe,
		.remove = ion_drv_remove,
		.driver = {
				.name = "ion-drv"
		}
};

static struct platform_device ion_device = {
		.name = "ion-drv",
		.id = 0,
		.dev = {
				.platform_data = &ion_drv_platform_data,
		},

};

static int __init ion_init(void)
{
	IONMSG("ion_init()\n");
	if (platform_device_register(&ion_device)) {
		IONMSG("%s platform device register failed.\n", __func__);
		return -ENODEV;
	}
	if (platform_driver_register(&ion_driver)) {
		platform_device_unregister(&ion_device);
		IONMSG("%s platform driver register failed.\n", __func__);
		return -ENODEV;
	}
	return 0;
}

static void __exit ion_exit(void)
{
	platform_driver_unregister(&ion_driver);
	platform_device_unregister(&ion_device);
}

/*
 * 6.6 port: the 3.18 vendor tree built this with fs_initcall() as part of the
 * kernel image.  As an external module it is module_init()/module_exit(), and
 * the module needs the GPL tag because it uses GPL-only dma-buf/shrinker
 * symbols.
 */
module_init(ion_init);
module_exit(ion_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MediaTek ION (3.18 vendor ABI) ported to Linux 6.6");
MODULE_AUTHOR("MediaTek Inc. / Google Inc.");
