/*
 * drivers/staging/android/ion/compat_ion.c
 *
 * Copyright (C) 2013 Google, Inc.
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

/*
 * 6.6 port notes
 * --------------
 * The 3.18 implementation translated every 32-bit structure into a 64-bit
 * structure placed in *user* space with compat_alloc_user_space() and then
 * re-entered filp->f_op->unlocked_ioctl().  compat_alloc_user_space() was
 * removed from the kernel in 6.6 (it poked memory below the compat user stack
 * pointer), so this port translates into kernel memory instead and calls the
 * shared native ioctl core (ion_compat_ioctl_core()) directly.
 *
 * For ION_IOC_CUSTOM the nested ion_sys_data/ion_mm_data payload is also
 * translated into kernel memory; the MTK custom ioctl handlers accept that
 * through the "state 2" argument (kernel buffer + userspace handle ids, see
 * mtk/ion_drv.c).
 *
 * The on-the-wire 32-bit layouts below are unchanged from the 3.18 driver.
 */

#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "ion.h"
#include "ion_priv.h"
#include "compat_ion.h"
#include "mtk/ion_drv.h"

/* See drivers/staging/android/uapi/ion.h for the definition of these structs */
struct compat_ion_allocation_data {
	compat_size_t len;
	compat_size_t align;
	compat_uint_t heap_id_mask;
	compat_uint_t flags;
	compat_int_t handle;
};

struct compat_ion_custom_data {
	compat_uint_t cmd;
	compat_ulong_t arg;
};

struct compat_ion_handle_data {
	compat_int_t handle;
};

/* ion_custom_ioctl */
struct compat_ion_sys_cache_sync_param {
	union {
		compat_int_t handle;
		compat_uptr_t kernel_handle;
	};
	compat_uptr_t va;
	compat_size_t size;
	compat_uint_t sync_type;
};

struct compat_ion_sys_get_phys_param {
	union {
		compat_int_t handle;
		compat_uptr_t kernel_handle;
	};
	compat_uint_t phy_addr;
	compat_size_t len;
};

struct compat_ion_dma_param {
	union {
		compat_int_t handle;
		compat_uptr_t kernel_handle;
	};
	compat_uptr_t va;
	compat_size_t size;
	compat_uint_t dma_type;
	compat_uint_t dma_dir;
};

struct compat_ion_sys_client_name {
	char name[ION_MM_DBG_NAME_LEN];
};

struct compat_ion_sys_get_client_param {
	compat_uint_t client;
};

struct compat_ion_sys_data {
	compat_uint_t sys_cmd;
	union {
		struct compat_ion_sys_cache_sync_param cache_sync_param;
		struct compat_ion_sys_get_phys_param   get_phys_param;
		struct compat_ion_sys_get_client_param get_client_param;
		struct compat_ion_sys_client_name client_name_param;
		struct compat_ion_dma_param dma_param;
	};
};

struct compat_ion_mm_config_buffer_param {
	union {
		compat_int_t handle;
		compat_uptr_t kernel_handle;
	};
	compat_uint_t eModuleID;
	compat_uint_t security;
	compat_uint_t coherent;
};

struct compat_ion_mm_buf_debug_info {
	union {
		compat_int_t handle;
		compat_uptr_t kernel_handle;
	};
	char dbg_name[ION_MM_DBG_NAME_LEN];
	compat_uint_t value1;
	compat_uint_t value2;
	compat_uint_t value3;
	compat_uint_t value4;
};

struct compat_ion_mm_sf_buf_info {
	union {
		compat_int_t handle;
		compat_uptr_t kernel_handle;
	};
	unsigned int info[ION_MM_SF_BUF_INFO_LEN];
};

struct compat_ion_mm_data {
	compat_uint_t mm_cmd;
	union {
		struct compat_ion_mm_config_buffer_param config_buffer_param;
		struct compat_ion_mm_buf_debug_info  buf_debug_info_param;
		struct compat_ion_mm_sf_buf_info sf_buf_info_param;
	};
};

#define COMPAT_ION_IOC_ALLOC	_IOWR(ION_IOC_MAGIC, 0, \
				      struct compat_ion_allocation_data)
#define COMPAT_ION_IOC_FREE	_IOWR(ION_IOC_MAGIC, 1, \
				      struct compat_ion_handle_data)
#define COMPAT_ION_IOC_CUSTOM	_IOWR(ION_IOC_MAGIC, 6, \
				      struct compat_ion_custom_data)

/*
 * ABI guard: the 32-bit layouts below are what the stock 32-bit libion.so /
 * libion_mtk.so use.  The ioctl numbers they produce are the same ones the
 * 3.18 kernel accepted (verified by disassembly, see the HW doc).
 */
static_assert(sizeof(struct compat_ion_allocation_data) == 20);
static_assert(sizeof(struct compat_ion_handle_data) == 4);
static_assert(sizeof(struct compat_ion_custom_data) == 8);
static_assert(offsetof(struct compat_ion_sys_data, dma_param.dma_dir) == 20);
static_assert(offsetof(struct compat_ion_mm_data, config_buffer_param.coherent)
	      == 16);

/* ------------------------------------------------------------------ */
/* ION_IOC_ALLOC / ION_IOC_FREE                                        */
/* ------------------------------------------------------------------ */

static int compat_get_ion_allocation_data(
			struct compat_ion_allocation_data __user *data32,
			struct ion_allocation_data *data)
{
	struct compat_ion_allocation_data d;

	if (copy_from_user(&d, data32, sizeof(d)))
		return -EFAULT;

	memset(data, 0, sizeof(*data));
	data->len = d.len;
	data->align = d.align;
	data->heap_id_mask = d.heap_id_mask;
	data->flags = d.flags;
	data->handle = d.handle;

	return 0;
}

static int compat_put_ion_allocation_data(
			struct compat_ion_allocation_data __user *data32,
			struct ion_allocation_data *data)
{
	struct compat_ion_allocation_data d;

	if (copy_from_user(&d, data32, sizeof(d)))
		return -EFAULT;

	d.handle = data->handle;

	if (copy_to_user(data32, &d, sizeof(d)))
		return -EFAULT;

	return 0;
}

/* ------------------------------------------------------------------ */
/* MTK custom ioctl payloads: compat (32-bit) <-> native (64-bit)      */
/* ------------------------------------------------------------------ */

static int compat_get_ion_sys_data(struct compat_ion_sys_data __user *data32,
				   struct ion_sys_data *data)
{
	struct compat_ion_sys_data d;

	if (copy_from_user(&d, data32, sizeof(d)))
		return -EFAULT;

	memset(data, 0, sizeof(*data));
	data->sys_cmd = d.sys_cmd;

	switch (d.sys_cmd) {
	case ION_SYS_CACHE_SYNC:
		data->cache_sync_param.handle = d.cache_sync_param.handle;
		data->cache_sync_param.va =
			compat_ptr(d.cache_sync_param.va);
		data->cache_sync_param.size = d.cache_sync_param.size;
		data->cache_sync_param.sync_type =
			d.cache_sync_param.sync_type;
		break;
	case ION_SYS_GET_PHYS:
		data->get_phys_param.handle = d.get_phys_param.handle;
		data->get_phys_param.phy_addr = d.get_phys_param.phy_addr;
		data->get_phys_param.len = d.get_phys_param.len;
		break;
	case ION_SYS_GET_CLIENT:
		data->get_client_param.client = d.get_client_param.client;
		break;
	case ION_SYS_SET_CLIENT_NAME:
		memcpy(data->client_name_param.name,
		       d.client_name_param.name, ION_MM_DBG_NAME_LEN);
		break;
	case ION_SYS_DMA_OP:
		data->dma_param.handle = d.dma_param.handle;
		data->dma_param.va = compat_ptr(d.dma_param.va);
		data->dma_param.size = d.dma_param.size;
		data->dma_param.dma_type = d.dma_param.dma_type;
		data->dma_param.dma_dir = d.dma_param.dma_dir;
		break;
	default:
		/* ION_SYS_SET_HANDLE_BACKTRACE is a debug-only command and was
		 * not translated by the 3.18 compat code either.
		 */
		return -EINVAL;
	}

	return 0;
}

static int compat_put_ion_sys_data(struct compat_ion_sys_data __user *data32,
				   struct ion_sys_data *data)
{
	struct compat_ion_sys_data d;

	if (copy_from_user(&d, data32, sizeof(d)))
		return -EFAULT;

	switch (data->sys_cmd) {
	case ION_SYS_GET_PHYS:
		d.get_phys_param.handle = data->get_phys_param.handle;
		d.get_phys_param.phy_addr = data->get_phys_param.phy_addr;
		d.get_phys_param.len = data->get_phys_param.len;
		break;
	case ION_SYS_GET_CLIENT:
		d.get_client_param.client = data->get_client_param.client;
		break;
	default:
		/* nothing to return for SET/GET-cache/DMA ops */
		return 0;
	}

	if (copy_to_user(data32, &d, sizeof(d)))
		return -EFAULT;

	return 0;
}

static int compat_get_ion_mm_data(struct compat_ion_mm_data __user *data32,
				  struct ion_mm_data *data)
{
	struct compat_ion_mm_data d;

	if (copy_from_user(&d, data32, sizeof(d)))
		return -EFAULT;

	memset(data, 0, sizeof(*data));
	data->mm_cmd = d.mm_cmd;

	switch (d.mm_cmd) {
	case ION_MM_CONFIG_BUFFER:
		data->config_buffer_param.handle =
			d.config_buffer_param.handle;
		data->config_buffer_param.eModuleID =
			d.config_buffer_param.eModuleID;
		data->config_buffer_param.security =
			d.config_buffer_param.security;
		data->config_buffer_param.coherent =
			d.config_buffer_param.coherent;
		break;
	case ION_MM_SET_DEBUG_INFO:
	case ION_MM_GET_DEBUG_INFO:
		data->buf_debug_info_param.handle =
			d.buf_debug_info_param.handle;
		memcpy(data->buf_debug_info_param.dbg_name,
		       d.buf_debug_info_param.dbg_name, ION_MM_DBG_NAME_LEN);
		data->buf_debug_info_param.value1 =
			d.buf_debug_info_param.value1;
		data->buf_debug_info_param.value2 =
			d.buf_debug_info_param.value2;
		data->buf_debug_info_param.value3 =
			d.buf_debug_info_param.value3;
		data->buf_debug_info_param.value4 =
			d.buf_debug_info_param.value4;
		break;
	case ION_MM_SET_SF_BUF_INFO:
	case ION_MM_GET_SF_BUF_INFO:
		data->sf_buf_info_param.handle =
			d.sf_buf_info_param.handle;
		memcpy(data->sf_buf_info_param.info, d.sf_buf_info_param.info,
		       sizeof(data->sf_buf_info_param.info));
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int compat_put_ion_mm_data(struct compat_ion_mm_data __user *data32,
				  struct ion_mm_data *data)
{
	struct compat_ion_mm_data d;

	if (copy_from_user(&d, data32, sizeof(d)))
		return -EFAULT;

	switch (data->mm_cmd) {
	case ION_MM_GET_DEBUG_INFO:
		d.buf_debug_info_param.handle =
			data->buf_debug_info_param.handle;
		memcpy(d.buf_debug_info_param.dbg_name,
		       data->buf_debug_info_param.dbg_name, ION_MM_DBG_NAME_LEN);
		d.buf_debug_info_param.value1 =
			data->buf_debug_info_param.value1;
		d.buf_debug_info_param.value2 =
			data->buf_debug_info_param.value2;
		d.buf_debug_info_param.value3 =
			data->buf_debug_info_param.value3;
		d.buf_debug_info_param.value4 =
			data->buf_debug_info_param.value4;
		break;
	case ION_MM_GET_SF_BUF_INFO:
		d.sf_buf_info_param.handle =
			data->sf_buf_info_param.handle;
		memcpy(d.sf_buf_info_param.info, data->sf_buf_info_param.info,
		       sizeof(d.sf_buf_info_param.info));
		break;
	default:
		return 0;
	}

	if (copy_to_user(data32, &d, sizeof(d)))
		return -EFAULT;

	return 0;
}

/* ------------------------------------------------------------------ */
/* compat ioctl entry point                                            */
/* ------------------------------------------------------------------ */

static long compat_ion_custom_ioctl(struct ion_client *client,
				    struct compat_ion_custom_data __user *data32)
{
	struct compat_ion_custom_data d;
	union ion_ioctl_data kdata;
	void *karg = NULL;
	long ret;
	int err = 0;

	if (copy_from_user(&d, data32, sizeof(d)))
		return -EFAULT;

	switch (d.cmd) {
	case ION_CMD_SYSTEM:
		karg = kzalloc(sizeof(struct ion_sys_data), GFP_KERNEL);
		if (!karg)
			return -ENOMEM;
		err = compat_get_ion_sys_data(compat_ptr(d.arg), karg);
		break;
	case ION_CMD_MULTIMEDIA:
		karg = kzalloc(sizeof(struct ion_mm_data), GFP_KERNEL);
		if (!karg)
			return -ENOMEM;
		err = compat_get_ion_mm_data(compat_ptr(d.arg), karg);
		break;
	default:
		return -ENOTTY;
	}

	if (err) {
		kfree(karg);
		return err;
	}

	memset(&kdata, 0, sizeof(kdata));
	kdata.custom.cmd = d.cmd;
	kdata.custom.arg = (unsigned long)karg;

	ret = ion_compat_ioctl_core(client, ION_IOC_CUSTOM, &kdata);

	if (!ret) {
		if (d.cmd == ION_CMD_SYSTEM)
			err = compat_put_ion_sys_data(compat_ptr(d.arg), karg);
		else
			err = compat_put_ion_mm_data(compat_ptr(d.arg), karg);
	}

	kfree(karg);

	return ret ? ret : err;
}

long compat_ion_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct ion_client *client = filp->private_data;
	union ion_ioctl_data kdata;
	int err;

	switch (cmd) {
	case COMPAT_ION_IOC_ALLOC:
		memset(&kdata, 0, sizeof(kdata));
		err = compat_get_ion_allocation_data(compat_ptr(arg),
						     &kdata.allocation);
		if (err)
			return err;

		err = ion_compat_ioctl_core(client, ION_IOC_ALLOC, &kdata);
		if (err)
			return err;

		return compat_put_ion_allocation_data(compat_ptr(arg),
						      &kdata.allocation);

	case COMPAT_ION_IOC_FREE:
	{
		struct compat_ion_handle_data __user *h32 = compat_ptr(arg);
		struct compat_ion_handle_data h;

		if (copy_from_user(&h, h32, sizeof(h)))
			return -EFAULT;

		memset(&kdata, 0, sizeof(kdata));
		kdata.handle.handle = h.handle;

		return ion_compat_ioctl_core(client, ION_IOC_FREE, &kdata);
	}
	case COMPAT_ION_IOC_CUSTOM:
		return compat_ion_custom_ioctl(client, compat_ptr(arg));

	/*
	 * struct ion_fd_data is {int handle; int fd;} on both 32-bit and
	 * 64-bit, and the ioctl command number encodes the same 8-byte size,
	 * so these can be forwarded unchanged (exactly as on 3.18).
	 */
	case ION_IOC_SHARE:
	case ION_IOC_MAP:
	case ION_IOC_IMPORT:
	case ION_IOC_SYNC:
		if (!filp->f_op || !filp->f_op->unlocked_ioctl)
			return -ENOTTY;
		return filp->f_op->unlocked_ioctl(filp, cmd,
						(unsigned long)compat_ptr(arg));

	default:
		IONMSG("compat_ion_ioctl : No such command!! 0x%x\n", cmd);
		return -ENOIOCTLCMD;
	}
}
