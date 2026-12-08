// SPDX-License-Identifier: GPL-2.0
/*
 * Temporary nikel first-stage userspace beacon.
 * Writing to /dev/nikel_reset triggers the MTK top-RGU software reset.
 * If the initramfs can open and write it, 6.6 reached userspace.
 */
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>

#define NIKEL_RGU_BASE	0x10007000
#define NIKEL_RGU_MODE	0x00
#define NIKEL_RGU_SWRST	0x14
#define NIKEL_RGU_MODE_KEY_EN	0x22000001
#define NIKEL_RGU_SWRST_KEY	0x1209

static ssize_t nikel_reset_write(struct file *file, const char __user *buf,
				 size_t count, loff_t *ppos)
{
	void __iomem *base;

	base = ioremap(NIKEL_RGU_BASE, 0x100);
	if (!base)
		return -ENOMEM;

	writel(NIKEL_RGU_MODE_KEY_EN, base + NIKEL_RGU_MODE);
	writel(NIKEL_RGU_SWRST_KEY, base + NIKEL_RGU_SWRST);
	iounmap(base);

	return count;
}

static const struct file_operations nikel_reset_fops = {
	.owner = THIS_MODULE,
	.write = nikel_reset_write,
};

static struct miscdevice nikel_reset_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "nikel_reset",
	.fops = &nikel_reset_fops,
	.mode = 0600,
};

static int __init nikel_userspace_reset_init(void)
{
	return misc_register(&nikel_reset_misc);
}
device_initcall(nikel_userspace_reset_init);
