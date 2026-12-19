// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_irtx - consumer IR transmitter for the Redmi Note 4 (nikel, MT6797M).
 *
 * The DT node (mediatek,irtx @ 0x1101d000) is present and okay, but there is
 * no 6.6 driver for the block, the vendor pinctrl node does not probe, and the
 * MT6797 legacy PWM memory-mode provider that the 3.18 driver used to play the
 * mark/space envelope is not in this kernel.  A faithful hardware-carrier port
 * would therefore need the whole MTK PWM memory-mode block as well.
 *
 * Hardware experiments (see docs/IR-2026-12-14.md) showed the IRTX block only
 * copies its registers while it is idle and gets stuck once a transmission is
 * started without the PWM feed, and that the pad input path is disconnected
 * in IRTX_OUT mux mode, so the carrier cannot be observed without an external
 * receiver.  This driver therefore generates the 38 kHz carrier in software on
 * GPIO137 (the IR-exclusive pad, mux mode 5 = IRTX_OUT, mode 0 = GPIO) and
 * uses the raw GPIO set/clear registers, the same pattern as nikel_leds.c.
 *
 * ABI (matches the stock consumerir.mt6797.so and vendor mt_irtx):
 *   open("/dev/irtx", O_RDWR)                  exclusive
 *   ioctl(fd, 0x40045200, &u32 carrier_hz)    IRTX_IOC_SET_CARRIER_FREQ
 *   ioctl(fd, 0x4004520a, &u32 enable)        IRTX_IOC_SET_IRTX_LED_EN
 *   write(fd, pattern, count)                 count bytes, u32 alternating
 *                                             mark/space durations in us,
 *                                             first entry is a mark
 *   write() blocks until the pattern has been played.
 *
 * The driver never writes the IRTX register block, never claims the IRTX
 * clock, PWM, regulators or any other pin, and leaves GPIO137 in its LED-off
 * state (mode 0, output low) after every transmit, on last close and on
 * module unload.
 */

#include <linux/atomic.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/ioctl.h>
#include <linux/ktime.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/sched.h>
#include <linux/sched/rt.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define NK_IRTX_GPIO_BASE	0x10005000UL
#define NK_IRTX_BLOCK_BASE	0x1101d000UL
#define NK_IRTX_GPIO		137
#define NK_IRTX_MAX_PATTERN	1024	/* entries (u32) */
#define NK_IRTX_MAX_TOTAL_US	2000000	/* 2 s */
#define NK_IRTX_MIN_HZ		30000
#define NK_IRTX_MAX_HZ		60000
#define NK_IRTX_DEFAULT_HZ	38000

/* Stock kernel ABI (include/uapi/linux/irtx.h of the vendor tree). */
#define NK_IRTX_IOC_SET_CARRIER_FREQ	_IOW('R', 0, unsigned int)
#define NK_IRTX_IOC_SET_IRTX_LED_EN	_IOW('R', 10, unsigned int)

/* GPIO137: bank 4 (pins 128..159), bit 9. */
#define NK_GPIO_DIR_OFF		((NK_IRTX_GPIO / 32) * 0x10)
#define NK_GPIO_OUT_OFF		(0x100 + (NK_IRTX_GPIO / 32) * 0x10)
#define NK_GPIO_MODE_OFF	(0x300 + (NK_IRTX_GPIO / 8) * 0x10)
#define NK_GPIO_MODE_SHIFT	((NK_IRTX_GPIO % 8) * 4)
#define NK_GPIO_BIT		BIT(NK_IRTX_GPIO % 32)
/* OUT register has set (+4) and clear (+8) aliases on MT6797. */
#define NK_GPIO_OUT_SET_OFF	(NK_GPIO_OUT_OFF + 0x4)
#define NK_GPIO_OUT_CLR_OFF	(NK_GPIO_OUT_OFF + 0x8)

struct nk_irtx_stats {
	u64 cycles;
	u64 sum_high_ns;
	u64 max_high_err_ns;
	u64 max_period_err_ns;
	u64 max_mark_err_ns;
	u64 max_space_err_ns;
	u64 actual_total_ns;
	u32 mark_count;
	u32 space_count;
	u64 requested_total_us;
	u32 carrier_hz;
	u32 last_count;
	u32 last_error;
};

struct nk_irtx {
	struct device *dev;
	void __iomem *gpio;
	void __iomem *irtx;	/* ioremapped for the probe line only */
	struct miscdevice misc;
	struct mutex tx_lock;	/* one write at a time */
	atomic_t opened;
	u32 carrier_hz;
	u64 period_ns;
	u64 on_ns;
	bool led_enabled;
	/* last-transmit measurements, protected by tx_lock */
	struct nk_irtx_stats stats;
};

static bool nk_use_rt = true;
module_param_named(rt, nk_use_rt, bool, 0644);
MODULE_PARM_DESC(rt, "run the transmit in SCHED_FIFO priority 1 (default: 1)");

/*
 * Pad helpers.  Mode 0 is plain GPIO; the OUT set/clear aliases avoid a
 * read-modify-write of a register shared with pins 128..159.
 */
static void nk_pad_off(struct nk_irtx *ir)
{
	writel(NK_GPIO_BIT, ir->gpio + NK_GPIO_OUT_CLR_OFF);
}

static void nk_pad_level(struct nk_irtx *ir, int on)
{
	if (on)
		writel(NK_GPIO_BIT, ir->gpio + NK_GPIO_OUT_SET_OFF);
	else
		nk_pad_off(ir);
}

static void nk_pad_to_gpio(struct nk_irtx *ir)
{
	u32 v = readl(ir->gpio + NK_GPIO_MODE_OFF);

	v &= ~(0xfu << NK_GPIO_MODE_SHIFT);
	writel(v, ir->gpio + NK_GPIO_MODE_OFF);
	writel(NK_GPIO_BIT, ir->gpio + NK_GPIO_DIR_OFF + 0x4);
	nk_pad_off(ir);
}

static inline void nk_spin_until(u64 deadline_ns)
{
	while (ktime_before(ktime_get_ns(), deadline_ns))
		cpu_relax();
}

/*
 * Play one mark.  The carrier is toggled with absolute per-edge deadlines so
 * there is no cumulative drift; a late wakeup simply resynchronises the next
 * period.  Preemption is enabled the whole time (no local_irq_disable).
 */
static u64 nk_burst(struct nk_irtx *ir, u64 duration_ns)
{
	u64 start = ktime_get_ns();
	u64 end = start + duration_ns;
	u64 high_start = start;
	u64 prev_high_start = 0;
	u64 sum_high = 0;
	u64 max_high_err = 0;
	u64 max_period_err = 0;
	u64 on = ir->on_ns;
	u64 period = ir->period_ns;
	u64 cycles = 0;
	u64 hi_end;

	while (ktime_before(high_start, end)) {
		u64 t1;

		if (prev_high_start) {
			u64 d = high_start - prev_high_start;
			u64 err = d > period ? d - period : period - d;

			if (err > max_period_err)
				max_period_err = err;
		}
		prev_high_start = high_start;

		nk_pad_level(ir, 1);
		hi_end = high_start + on;
		nk_spin_until(hi_end);
		nk_pad_level(ir, 0);
		t1 = ktime_get_ns();

		if (t1 - high_start > on) {
			u64 err = t1 - high_start - on;

			if (err > max_high_err)
				max_high_err = err;
		}
		sum_high += t1 - high_start;
		cycles++;

		high_start += period;
		if (ktime_before(high_start, t1))
			high_start = t1 + 1;	/* resync after a late wakeup */
		nk_spin_until(ktime_before(high_start, end) ? high_start : end);
	}

	/* keep the pad low for the last off part of the mark */
	nk_spin_until(end);
	nk_pad_off(ir);

	ir->stats.sum_high_ns += sum_high;
	ir->stats.cycles += cycles;
	if (cycles) {
		u64 avg = sum_high / cycles;

		if (avg > on && avg - on > max_high_err)
			max_high_err = avg - on;
		if (on > avg && on - avg > max_high_err)
			max_high_err = on - avg;
	}
	if (max_high_err > ir->stats.max_high_err_ns)
		ir->stats.max_high_err_ns = max_high_err;
	if (max_period_err > ir->stats.max_period_err_ns)
		ir->stats.max_period_err_ns = max_period_err;

	return cycles;
}

/*
 * Idle-wait a space.  Long spaces sleep (with a small hrtimer margin) and the
 * last 100 us are spun on the arch counter; short spaces are spun directly.
 */
static void nk_space(u64 duration_ns)
{
	u64 start = ktime_get_ns();
	u64 end = start + duration_ns;

	if (duration_ns > 200000) {
		ktime_t exp = ns_to_ktime(end - 100000);

		if (ktime_before(ktime_get(), exp))
			schedule_hrtimeout(&exp, HRTIMER_MODE_ABS);
	}
	nk_spin_until(end);
}

static void nk_set_carrier(struct nk_irtx *ir, u32 hz)
{
	ir->carrier_hz = hz;
	ir->period_ns = DIV_ROUND_CLOSEST_ULL(1000000000ULL, hz);
	ir->on_ns = ir->period_ns / 3;
	if (!ir->on_ns)
		ir->on_ns = 1;
}

/* Must be called with tx_lock held. */
static int nk_transmit(struct nk_irtx *ir, const u32 *pattern, u32 count)
{
	struct nk_irtx_stats *st = &ir->stats;
	u64 start, total_requested = 0;
	u32 i;
	int ret = 0;
	bool rt_set = false;

	memset(st, 0, sizeof(*st));
	st->carrier_hz = ir->carrier_hz;
	st->last_count = count;

	for (i = 0; i < count; i++) {
		if (pattern[i] > NK_IRTX_MAX_TOTAL_US)
			return -EINVAL;
		total_requested += pattern[i];
		if (total_requested > NK_IRTX_MAX_TOTAL_US)
			return -EINVAL;
	}
	st->requested_total_us = total_requested;

	if (nk_use_rt && current->policy == SCHED_NORMAL && task_nice(current) == 0) {
		sched_set_fifo_low(current);
		rt_set = true;
	}

	nk_pad_to_gpio(ir);
	start = ktime_get_ns();

	for (i = 0; i < count; i++) {
		u64 want = (u64)pattern[i] * 1000;
		u64 t0 = ktime_get_ns();

		if (signal_pending(current)) {
			ret = -EINTR;
			break;
		}

		if ((i & 1) == 0) {
			nk_burst(ir, want);
			st->mark_count++;
		} else {
			nk_space(want);
			st->space_count++;
		}

		if ((i & 1) == 0) {
			u64 got = ktime_get_ns() - t0;
			u64 err = got > want ? got - want : want - got;

			if (err > st->max_mark_err_ns)
				st->max_mark_err_ns = err;
		} else {
			u64 got = ktime_get_ns() - t0;
			u64 err = got > want ? got - want : want - got;

			if (err > st->max_space_err_ns)
				st->max_space_err_ns = err;
		}
	}

	nk_pad_off(ir);
	st->actual_total_ns = ktime_get_ns() - start;
	st->last_error = ret;

	if (rt_set)
		sched_set_normal(current, 0);

	return ret;
}

static int nk_open(struct inode *inode, struct file *file)
{
	struct nk_irtx *ir = container_of(file->private_data, struct nk_irtx, misc);

	if (atomic_cmpxchg(&ir->opened, 0, 1) != 0)
		return -EBUSY;

	file->private_data = ir;
	nk_set_carrier(ir, NK_IRTX_DEFAULT_HZ);
	ir->led_enabled = false;
	nk_pad_to_gpio(ir);
	return 0;
}

static int nk_release(struct inode *inode, struct file *file)
{
	struct nk_irtx *ir = file->private_data;

	nk_pad_off(ir);
	atomic_set(&ir->opened, 0);
	return 0;
}

static ssize_t nk_read(struct file *file, char __user *buf, size_t count,
		       loff_t *ppos)
{
	return 0;
}

static long nk_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct nk_irtx *ir = file->private_data;
	u32 val;

	switch (cmd) {
	case NK_IRTX_IOC_SET_CARRIER_FREQ:
		if (copy_from_user(&val, (void __user *)arg, sizeof(val)))
			return -EFAULT;
		if (val < NK_IRTX_MIN_HZ || val > NK_IRTX_MAX_HZ)
			return -EINVAL;
		mutex_lock(&ir->tx_lock);
		nk_set_carrier(ir, val);
		mutex_unlock(&ir->tx_lock);
		dev_dbg(ir->dev, "carrier %u Hz\n", val);
		return 0;
	case NK_IRTX_IOC_SET_IRTX_LED_EN:
		if (copy_from_user(&val, (void __user *)arg, sizeof(val)))
			return -EFAULT;
		ir->led_enabled = val != 0;
		/* Never leave the LED statically on: only carrier bursts emit. */
		nk_pad_off(ir);
		dev_dbg(ir->dev, "LED enable %u\n", val ? 1 : 0);
		return 0;
	default:
		return -ENOTTY;
	}
}

static ssize_t nk_write(struct file *file, const char __user *ubuf,
			size_t count, loff_t *ppos)
{
	struct nk_irtx *ir = file->private_data;
	u32 *pattern;
	int ret;

	if (count == 0 || count % sizeof(u32) != 0)
		return -EINVAL;
	if (count / sizeof(u32) < 2 || count / sizeof(u32) > NK_IRTX_MAX_PATTERN)
		return -EINVAL;
	if ((count / sizeof(u32)) & 1)
		return -EINVAL;

	pattern = memdup_user(ubuf, count);
	if (IS_ERR(pattern))
		return PTR_ERR(pattern);

	if (!mutex_trylock(&ir->tx_lock)) {
		kfree(pattern);
		return -EBUSY;
	}

	ret = nk_transmit(ir, pattern, count / sizeof(u32));
	mutex_unlock(&ir->tx_lock);
	kfree(pattern);

	if (ret)
		return ret;
	return count;
}

static const struct file_operations nk_fops = {
	.owner = THIS_MODULE,
	.open = nk_open,
	.release = nk_release,
	.read = nk_read,
	.write = nk_write,
	.unlocked_ioctl = nk_ioctl,
	.llseek = no_llseek,
};

static ssize_t last_transmit_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	struct nk_irtx *ir = dev_get_drvdata(dev);
	struct nk_irtx_stats st;

	mutex_lock(&ir->tx_lock);
	st = ir->stats;
	mutex_unlock(&ir->tx_lock);

	return sysfs_emit(buf,
		"carrier_hz=%u\n"
		"pattern_entries=%u\n"
		"requested_total_us=%llu\n"
		"actual_total_ns=%llu\n"
		"result=%d\n"
		"marks=%u spaces=%u carrier_cycles=%llu\n"
		"high_avg_ns=%llu\n"
		"high_err_max_ns=%llu\n"
		"period_err_max_ns=%llu\n"
		"mark_err_max_ns=%llu\n"
		"space_err_max_ns=%llu\n",
		st.carrier_hz, st.last_count, st.requested_total_us,
		st.actual_total_ns, st.last_error, st.mark_count, st.space_count,
		st.cycles, st.cycles ? st.sum_high_ns / st.cycles : 0,
		st.max_high_err_ns, st.max_period_err_ns, st.max_mark_err_ns,
		st.max_space_err_ns);
}
static DEVICE_ATTR_RO(last_transmit);

static int nk_probe(struct platform_device *pdev)
{
	struct nk_irtx *ir;
	u32 cfg;
	int ret;

	ir = devm_kzalloc(&pdev->dev, sizeof(*ir), GFP_KERNEL);
	if (!ir)
		return -ENOMEM;

	ir->dev = &pdev->dev;
	ir->gpio = devm_ioremap(&pdev->dev, NK_IRTX_GPIO_BASE, 0x1000);
	if (!ir->gpio)
		return -ENOMEM;

	/*
	 * Map the IRTX block only to read the ID/status for the probe line; it
	 * is never written.  The block wedges if STRT is set without the PWM
	 * memory feed and there is no reset in this kernel.  It is not needed
	 * for the software carrier.
	 */
	ir->irtx = devm_ioremap(&pdev->dev, NK_IRTX_BLOCK_BASE, 0x1000);
	if (!ir->irtx) {
		dev_warn(&pdev->dev, "cannot map IRTX block\n");
		cfg = 0;
	} else {
		cfg = readl(ir->irtx + 0x0);
	}

	mutex_init(&ir->tx_lock);
	atomic_set(&ir->opened, 0);
	nk_set_carrier(ir, NK_IRTX_DEFAULT_HZ);
	ir->led_enabled = false;

	nk_pad_to_gpio(ir);

	ir->misc.minor = MISC_DYNAMIC_MINOR;
	ir->misc.name = "irtx";
	ir->misc.fops = &nk_fops;
	ir->misc.parent = &pdev->dev;
	ir->misc.mode = 0600;
	/* file->private_data is set by the misc core to this struct */
	ret = misc_register(&ir->misc);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "misc_register failed\n");

	platform_set_drvdata(pdev, ir);
	ret = device_create_file(&pdev->dev, &dev_attr_last_transmit);
	if (ret)
		dev_warn(&pdev->dev, "cannot create last_transmit: %d\n", ret);

	dev_info(&pdev->dev,
		 "GPIO%u carrier %u Hz mode=software-gpio irtx@0x1101d000 cfg=0x%08x\n",
		 NK_IRTX_GPIO, NK_IRTX_DEFAULT_HZ, cfg);
	return 0;
}

static int nk_remove(struct platform_device *pdev)
{
	struct nk_irtx *ir = platform_get_drvdata(pdev);

	device_remove_file(&pdev->dev, &dev_attr_last_transmit);
	nk_pad_off(ir);
	misc_deregister(&ir->misc);
	return 0;
}

static struct platform_driver nk_irtx_driver = {
	.probe = nk_probe,
	.remove = nk_remove,
	.driver = {
		.name = "nikel-irtx",
	},
};

static struct platform_device *nk_irtx_pdev;

/*
 * The IRTX DT node carries pinctrl-0/1 phandles to the mt6797 pinctrl node,
 * whose driver fails probe (-22) on this port.  fw_devlink treats those as hard
 * suppliers and keeps the node's platform device in the deferred list forever,
 * even though this driver never uses pinctrl (it drives GPIO137 raw and maps
 * the IRTX block read-only).  Rather than fight the core, register a small
 * synthetic platform device with the same name and no firmware node.
 */
static int __init nk_irtx_init(void)
{
	int ret;

	ret = platform_driver_register(&nk_irtx_driver);
	if (ret)
		return ret;

	nk_irtx_pdev = platform_device_register_simple("nikel-irtx",
						       PLATFORM_DEVID_NONE,
						       NULL, 0);
	if (IS_ERR(nk_irtx_pdev)) {
		ret = PTR_ERR(nk_irtx_pdev);
		platform_driver_unregister(&nk_irtx_driver);
		return ret;
	}
	return 0;
}
module_init(nk_irtx_init);

static void __exit nk_irtx_exit(void)
{
	platform_device_unregister(nk_irtx_pdev);
	platform_driver_unregister(&nk_irtx_driver);
}
module_exit(nk_irtx_exit);

MODULE_DESCRIPTION("Consumer IR transmitter (GPIO137 software carrier) for nikel");
MODULE_LICENSE("GPL");
