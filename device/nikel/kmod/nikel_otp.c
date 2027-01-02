// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_otp - minimal /dev/otp for the Redmi Note 4 (MT6797) modem stack.
 *
 * The stock 3.18 kernel ships drivers/mmc/host/mediatek/mt6797/emmc_otp.c,
 * a misc device exposing the eMMC write-protect group reserved for CCCI as
 * /dev/otp with the ioctl ABI used by the stock 32-bit ccci_fsd and
 * nvram_daemon:
 *
 *   EMMC_OTP_GET_LENGTH  _IOW('k', 1, int)   -> QLength / status
 *   EMMC_OTP_READ        _IOW('k', 2, int)   Offset/Length/BufferPtr -> status
 *   EMMC_OTP_WRITE       _IOW('k', 3, int)   Offset/Length/BufferPtr -> status
 *
 * When QLength is queried with status == "ccci" the driver returns the size
 * of the CCCI user region (2 MiB); otherwise it returns the write-protect
 * group size minus that region (also 2 MiB on this eMMC).
 *
 * The OTP region is the write-protect group containing the "otp" partition,
 * aligned up to the group size (4 MiB).  Instead of issuing raw MMC commands
 * from this module, the same blocks are reached through the partition block
 * device, which is all the modem needs.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/compat.h>
#include <linux/blkdev.h>
#include <linux/bio.h>
#include <linux/mm.h>
#include <linux/slab.h>

#define OTP_DEV_NAME		"otp"
#define OTP_PART_PATH		"/dev/block/by-name/otp"
#define OTP_PART_FALLBACK	"/dev/block/mmcblk0p30"

#define EMMC_OTP_MAGIC		'k'
#define EMMC_OTP_GET_LENGTH	_IOW(EMMC_OTP_MAGIC, 1, int)
#define EMMC_OTP_READ		_IOW(EMMC_OTP_MAGIC, 2, int)
#define EMMC_OTP_WRITE		_IOW(EMMC_OTP_MAGIC, 3, int)

#define EMMC_OTP_SUCCESS	0
#define EMMC_OTP_ERROR_IO	-5

/* eMMC geometry: one write-protect group is 4 MiB; 2 MiB reserved for CCCI */
#define OTP_WP_GROUP_BYTES	(4u * 1024 * 1024)
#define OTP_CCCI_USER_BYTES	(2u * 1024 * 1024)
#define OTP_BLK_SIZE		512

struct otp_ctl {
	unsigned int QLength;
	unsigned int Offset;
	unsigned int Length;
	char *BufferPtr;
	unsigned int status;
};

#ifdef CONFIG_COMPAT
struct compat_otp_ctl {
	compat_uint_t QLength;
	compat_uint_t Offset;
	compat_uint_t Length;
	compat_uptr_t BufferPtr;
	unsigned int status;
};
#endif

static struct bdev_handle *otp_open_bdev(void)
{
	struct bdev_handle *h;

	h = bdev_open_by_path(OTP_PART_PATH,
			      BLK_OPEN_READ | BLK_OPEN_WRITE, NULL, NULL);
	if (IS_ERR(h))
		h = bdev_open_by_path(OTP_PART_FALLBACK,
				      BLK_OPEN_READ | BLK_OPEN_WRITE, NULL, NULL);
	if (IS_ERR(h))
		h = bdev_open_by_path(OTP_PART_PATH, BLK_OPEN_READ, NULL, NULL);
	if (IS_ERR(h))
		h = bdev_open_by_path(OTP_PART_FALLBACK, BLK_OPEN_READ, NULL, NULL);
	if (IS_ERR(h))
		return NULL;
	return h;
}

static sector_t otp_region_rel_sector(struct block_device *bdev)
{
	sector_t start = get_start_sect(bdev);
	sector_t wp_sectors = OTP_WP_GROUP_BYTES >> SECTOR_SHIFT;
	sector_t aligned = start;

	if (aligned % wp_sectors)
		aligned += wp_sectors - aligned % wp_sectors;
	return aligned - start;
}

static int otp_block_rw(struct block_device *bdev, sector_t sector,
			void *buf, bool write)
{
	struct bio *bio;
	struct page *page;
	int ret;

	page = alloc_page(GFP_KERNEL);
	if (!page)
		return -ENOMEM;

	if (write)
		memcpy(page_address(page), buf, OTP_BLK_SIZE);
	else
		memset(page_address(page), 0xff, OTP_BLK_SIZE);

	bio = bio_alloc(bdev, 1, write ? REQ_OP_WRITE : REQ_OP_READ, GFP_KERNEL);
	if (!bio) {
		__free_page(page);
		return -ENOMEM;
	}
	bio->bi_iter.bi_sector = sector;
	if (bio_add_page(bio, page, OTP_BLK_SIZE, 0) != OTP_BLK_SIZE) {
		bio_put(bio);
		__free_page(page);
		return -EIO;
	}
	ret = submit_bio_wait(bio);
	bio_put(bio);
	if (ret) {
		__free_page(page);
		return ret;
	}
	if (!write)
		memcpy(buf, page_address(page), OTP_BLK_SIZE);
	__free_page(page);
	return 0;
}

static int otp_access(struct block_device *bdev, bool write, unsigned int offset,
		      void *buf, unsigned int length, unsigned int *status)
{
	sector_t rel = otp_region_rel_sector(bdev);
	u8 *p = buf;
	u8 tmp[OTP_BLK_SIZE];

	if (offset > OTP_WP_GROUP_BYTES ||
	    length > OTP_WP_GROUP_BYTES - offset) {
		*status = EMMC_OTP_ERROR_IO;
		return -EINVAL;
	}

	while (length) {
		u32 blkno = offset / OTP_BLK_SIZE;
		u32 off = offset % OTP_BLK_SIZE;
		u32 n = min(length, OTP_BLK_SIZE - off);
		int ret;

		ret = otp_block_rw(bdev, rel + blkno, tmp, false);
		if (ret) {
			*status = EMMC_OTP_ERROR_IO;
			return ret;
		}
		if (write) {
			memcpy(tmp + off, p, n);
			ret = otp_block_rw(bdev, rel + blkno, tmp, true);
			if (ret) {
				*status = EMMC_OTP_ERROR_IO;
				return ret;
			}
		} else {
			memcpy(p, tmp + off, n);
		}
		p += n;
		offset += n;
		length -= n;
	}
	*status = EMMC_OTP_SUCCESS;
	return 0;
}

static long otp_do_ioctl(unsigned int cmd, struct otp_ctl *ctl)
{
	struct bdev_handle *h;
	char *buf = NULL;
	long ret = 0;

	switch (cmd) {
	case EMMC_OTP_GET_LENGTH:
		if (ctl->status == 0x69636363) /* "ccci" */
			ctl->QLength = OTP_CCCI_USER_BYTES;
		else
			ctl->QLength = OTP_WP_GROUP_BYTES - OTP_CCCI_USER_BYTES;
		ctl->status = EMMC_OTP_SUCCESS;
		return 0;
	case EMMC_OTP_READ:
	case EMMC_OTP_WRITE:
		break;
	default:
		return -EINVAL;
	}

	if (ctl->Length == 0 || ctl->Length > OTP_WP_GROUP_BYTES)
		return -EINVAL;

	buf = kzalloc(ctl->Length, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;

	if (cmd == EMMC_OTP_READ) {
		memset(buf, 0xff, ctl->Length);
	} else if (copy_from_user(buf, ctl->BufferPtr, ctl->Length)) {
		ret = -EFAULT;
		goto out;
	}

	h = otp_open_bdev();
	if (!h) {
		ret = -ENODEV;
		goto out;
	}

	ret = otp_access(h->bdev, cmd == EMMC_OTP_WRITE, ctl->Offset, buf,
			 ctl->Length, &ctl->status);
	bdev_release(h);

	if (!ret && cmd == EMMC_OTP_READ &&
	    copy_to_user(ctl->BufferPtr, buf, ctl->Length))
		ret = -EFAULT;

out:
	kfree(buf);
	return ret;
}

static long otp_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct otp_ctl ctl;
	long ret;

	if (copy_from_user(&ctl, (void __user *)arg, sizeof(ctl)))
		return -EFAULT;
	ret = otp_do_ioctl(cmd, &ctl);
	if (copy_to_user((void __user *)arg, &ctl, sizeof(ctl)))
		return -EFAULT;
	return ret;
}

#ifdef CONFIG_COMPAT
static long otp_compat_ioctl(struct file *file, unsigned int cmd,
			     unsigned long arg)
{
	struct compat_otp_ctl c32;
	struct otp_ctl ctl;
	long ret;

	if (copy_from_user(&c32, compat_ptr(arg), sizeof(c32)))
		return -EFAULT;
	ctl.QLength = c32.QLength;
	ctl.Offset = c32.Offset;
	ctl.Length = c32.Length;
	ctl.BufferPtr = compat_ptr(c32.BufferPtr);
	ctl.status = c32.status;

	ret = otp_do_ioctl(cmd, &ctl);

	c32.QLength = ctl.QLength;
	c32.status = ctl.status;
	if (copy_to_user(compat_ptr(arg), &c32, sizeof(c32)))
		return -EFAULT;
	return ret;
}
#endif

static int otp_open(struct inode *inode, struct file *file)
{
	return 0;
}

static const struct file_operations otp_fops = {
	.owner = THIS_MODULE,
	.open = otp_open,
	.unlocked_ioctl = otp_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = otp_compat_ioctl,
#endif
};

static struct miscdevice otp_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = OTP_DEV_NAME,
	.fops = &otp_fops,
	.mode = 0660,
};

static int __init otp_init(void)
{
	int ret;

	ret = misc_register(&otp_dev);
	if (ret) {
		pr_err("nikel_otp: misc_register failed: %d\n", ret);
		return ret;
	}
	pr_info("nikel_otp: /dev/otp registered\n");
	return 0;
}

static void __exit otp_exit(void)
{
	misc_deregister(&otp_dev);
}

module_init(otp_init);
module_exit(otp_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("nikel eMMC OTP misc device for the CCCI modem stack");
