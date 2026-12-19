// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_touch - bit-banged FocalTech FT5346 touchscreen for the Redmi
 * Note 4 (nikel, MT6797).
 *
 * The vendor touch is an FT5346 at i2c address 0x38.  The MTK I2C
 * controller does not complete transfers on this GKI bring-up (even the
 * known-good DA9214 times out with zero interrupt status), so this driver
 * talks to the controller over two GPIOs instead.  The same approach is
 * already used by the first stage to probe the DA9214.
 *
 * Wiring (vendor pin states):
 *   58   vtouch enable (active high)      - driven by init-probe
 *   68   reset (active low)               - driven by init-probe
 *   85   interrupt                        - unused (polled)
 *   I2C4 pads, one of:
 *     238 (SDA4_0) / 239 (SCL4_0)  func 1
 *     235 (SDA4_1) / 234 (SCL4_1)  func 3
 *     243 (SDA4_2) / 242 (SCL4_2)  func 3
 *
 * The driver probes all three pairs, picks the one that answers, and
 * polls the standard FT5x06 packet into the input subsystem.
 */

#include <linux/module.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/slab.h>

#define NT_MAX_POINTS	5
#define NT_PKT_LEN	(3 + NT_MAX_POINTS * 6)
#define NT_POLL_MS	10

#define NT_ADDR_W	0x70
#define NT_ADDR_R	0x71
#define NT_REG_MODE	0x00
#define NT_REG_CHIP_ID	0xa3
#define NT_REG_FW_VER	0xa6

#define NT_EVENT_UP	0x01
#define NT_EVENT_RESERVED 0x03

/*
 * The FT5346 reports the capacitive menu/home/back keys as ordinary touch
 * points below the bottom of the 1080x1920 panel (y ~= 2100).  The vendor DT
 * describes them as 100x40 cells centred on x = 160, 540 and 920.
 */
#define NT_KEY_Y_MIN	2000
#define NT_KEY_Y_LO	2080
#define NT_KEY_Y_HI	2120

#define GPIO_BASE	0x10005000UL

struct nt_key {
	unsigned short code;
	unsigned short x_lo;
	unsigned short x_hi;
};

static const struct nt_key nt_keys[] = {
	{ KEY_MENU,     110, 210 },
	{ KEY_HOMEPAGE, 490, 590 },
	{ KEY_BACK,     870, 970 },
};

struct nikel_touch {
	struct input_dev *input;
	struct delayed_work work;
	u32 sda;
	u32 scl;
	unsigned int id;
	unsigned int key_state;
};

static void __iomem *nt_gpio;
static struct nikel_touch *nt_dev;

static inline u32 nt_rd(u32 off)
{
	return readl(nt_gpio + off);
}

static inline void nt_wr(u32 off, u32 v)
{
	writel(v, nt_gpio + off);
}

static void nt_mode(u32 pin, u32 mode)
{
	u32 off = 0x300 + (pin / 8) * 0x10;
	u32 sh = (pin % 8) * 4;
	u32 v = nt_rd(off);

	v = (v & ~(0xfu << sh)) | ((mode & 0xfu) << sh);
	nt_wr(off, v);
}

static void nt_dir(u32 pin, int out)
{
	u32 off = (pin / 32) * 0x10;
	u32 bit = 1u << (pin % 32);
	u32 v = nt_rd(off);

	if (out)
		v |= bit;
	else
		v &= ~bit;
	nt_wr(off, v);
}

static void nt_set(u32 pin, int val)
{
	u32 off = 0x100 + (pin / 32) * 0x10;
	u32 bit = 1u << (pin % 32);
	u32 v = nt_rd(off);

	if (val)
		v |= bit;
	else
		v &= ~bit;
	nt_wr(off, v);
}

static int nt_get(u32 pin)
{
	u32 off = 0x200 + (pin / 32) * 0x10;

	return (nt_rd(off) >> (pin % 32)) & 1;
}

static void nt_dly(void)
{
	udelay(5);
}

static void nt_scl(int v)
{
	nt_set(nt_dev->scl, v);
	nt_dly();
}

static void nt_sda(int v)
{
	nt_set(nt_dev->sda, v);
	nt_dly();
}

static void nt_sda_release(void)
{
	nt_dir(nt_dev->sda, 0);
	nt_dly();
}

static void nt_sda_drive(void)
{
	nt_dir(nt_dev->sda, 1);
	nt_dly();
}

static void nt_start(void)
{
	nt_sda_drive();
	nt_sda(1);
	nt_scl(1);
	nt_sda(0);
	nt_scl(0);
}

static void nt_stop(void)
{
	nt_sda_drive();
	nt_sda(0);
	nt_scl(1);
	nt_sda(1);
}

static int nt_write_byte(u8 b)
{
	int i, ack;

	nt_sda_drive();
	for (i = 7; i >= 0; i--) {
		nt_sda((b >> i) & 1);
		nt_scl(1);
		nt_scl(0);
	}
	nt_sda_release();
	nt_scl(1);
	ack = nt_get(nt_dev->sda);
	nt_scl(0);
	nt_sda_drive();
	return ack;
}

static u8 nt_read_byte(int nack)
{
	u8 v = 0;
	int i;

	nt_sda_release();
	for (i = 0; i < 8; i++) {
		nt_scl(1);
		v = (v << 1) | nt_get(nt_dev->sda);
		nt_scl(0);
	}
	nt_sda_drive();
	nt_sda(nack ? 1 : 0);
	nt_scl(1);
	nt_scl(0);
	nt_sda(1);
	return v;
}

/* register read: START, addr+W, reg, START, addr+R, data..., STOP */
static int nt_read_reg(u8 reg, u8 *buf, int len)
{
	int i;

	nt_start();
	if (nt_write_byte(NT_ADDR_W) || nt_write_byte(reg)) {
		nt_stop();
		return -1;
	}
	nt_start();
	if (nt_write_byte(NT_ADDR_R)) {
		nt_stop();
		return -2;
	}
	for (i = 0; i < len; i++)
		buf[i] = nt_read_byte(i == len - 1);
	nt_stop();
	return 0;
}

static int nt_write_reg(u8 reg, u8 val)
{
	int rc;

	nt_start();
	rc = nt_write_byte(NT_ADDR_W) || nt_write_byte(reg) ||
	     nt_write_byte(val);
	nt_stop();
	return rc ? -1 : 0;
}

/* Configure a pad pair as open-drain GPIO for bit-banging. */
static void nt_select_pair(u32 sda, u32 scl, u32 mode)
{
	nt_dev->sda = sda;
	nt_dev->scl = scl;
	nt_mode(sda, 0);
	nt_mode(scl, 0);
	nt_dir(sda, 1);
	nt_dir(scl, 1);
	nt_set(sda, 1);
	nt_set(scl, 1);
	nt_dly();
	nt_dly();
}

static int nt_key_index(int x)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(nt_keys); i++)
		if (x >= nt_keys[i].x_lo && x <= nt_keys[i].x_hi)
			return i;

	return -1;
}

static void nt_poll(struct work_struct *work)
{
	struct nikel_touch *nt = container_of(to_delayed_work(work),
					      struct nikel_touch, work);
	struct input_dev *input = nt->input;
	u8 buf[NT_PKT_LEN];
	unsigned int seen = 0;
	int i;

	if (nt_read_reg(NT_REG_MODE, buf, sizeof(buf)) < 0)
		goto out;

	for (i = 0; i < NT_MAX_POINTS; i++) {
		const u8 *p = &buf[3 + i * 6];
		int type = p[0] >> 6;
		int x, y, id;

		if (type == NT_EVENT_RESERVED)
			continue;

		x = ((p[0] & 0x0f) << 8) | p[1];
		y = ((p[2] & 0x0f) << 8) | p[3];
		id = (p[2] >> 4) & 0x0f;

		/*
		 * Below the panel is the capacitive key area.  Never feed
		 * these points to the MT slots: they would otherwise become
		 * phantom touches clamped at the bottom edge.
		 */
		if (y >= NT_KEY_Y_MIN) {
			int k;

			if (type == NT_EVENT_UP)
				continue;
			if (y < NT_KEY_Y_LO || y > NT_KEY_Y_HI)
				continue;
			k = nt_key_index(x);
			if (k >= 0)
				seen |= 1u << k;
			continue;
		}

		/* Anything past the last display row is not a real touch. */
		if (y >= 1920)
			continue;

		if (id >= NT_MAX_POINTS)
			continue;

		input_mt_slot(input, id);
		if (input_mt_report_slot_state(input, MT_TOOL_FINGER,
					       type != NT_EVENT_UP)) {
			input_report_abs(input, ABS_MT_POSITION_X, x);
			input_report_abs(input, ABS_MT_POSITION_Y, y);
		}
	}

	/*
	 * Report only on state transitions, so holding a key does not repeat,
	 * and release keys that disappear from the packet (the controller
	 * does not always send an explicit up event).
	 */
	for (i = 0; i < ARRAY_SIZE(nt_keys); i++) {
		unsigned int bit = 1u << i;
		int down = !!(seen & bit);

		if (down != !!(nt->key_state & bit))
			input_report_key(input, nt_keys[i].code, down);
	}
	nt->key_state = seen;

	input_mt_report_pointer_emulation(input, true);
	input_sync(input);

out:
	schedule_delayed_work(&nt->work, msecs_to_jiffies(NT_POLL_MS));
}

static int __init nt_init(void)
{
	static const struct { u32 sda, scl, mode; const char *name; } pairs[] = {
		{ 238, 239, 1, "SDA4_0/SCL4_0" },
		{ 235, 234, 3, "SDA4_1/SCL4_1" },
		{ 243, 242, 3, "SDA4_2/SCL4_2" },
	};
	struct nikel_touch *nt;
	struct input_dev *input;
	int i, ret, found = -ENODEV;

	nt_gpio = ioremap(GPIO_BASE, 0x1000);
	if (!nt_gpio) {
		pr_err("nikel-touch: gpio ioremap failed\n");
		return -ENOMEM;
	}

	nt = kzalloc(sizeof(*nt), GFP_KERNEL);
	if (!nt) {
		ret = -ENOMEM;
		goto err_unmap;
	}
	nt_dev = nt;

	for (i = 0; i < ARRAY_SIZE(pairs); i++) {
		u8 id = 0, ver = 0;
		int try;

		nt_select_pair(pairs[i].sda, pairs[i].scl, pairs[i].mode);
		for (try = 0; try < 5; try++) {
			if (nt_read_reg(NT_REG_CHIP_ID, &id, 1) == 0 &&
			    id != 0x00 && id != 0xff)
				break;
			msleep(20);
		}
		pr_info("nikel-touch: pair %s id=%#x\n", pairs[i].name, id);
		if (try < 5) {
			nt->id = id;
			nt_read_reg(NT_REG_FW_VER, &ver, 1);
			pr_info("nikel-touch: FT5x06 fw=%#x on %s\n", ver,
				pairs[i].name);
			found = 0;
			break;
		}
	}

	if (found) {
		pr_err("nikel-touch: no FT5x06 on any I2C4 pad pair\n");
		ret = found;
		goto err_free;
	}

	/* Working mode (not gesture/factory mode). */
	nt_write_reg(NT_REG_MODE, 0x00);

	input = input_allocate_device();
	if (!input) {
		ret = -ENOMEM;
		goto err_free;
	}
	nt->input = input;

	input->name = "nikel-touch";
	input->id.bustype = BUS_I2C;
	/* Skyward only takes a touchscreen that reports itself as direct. */
	__set_bit(INPUT_PROP_DIRECT, input->propbit);
	input_set_capability(input, EV_KEY, BTN_TOUCH);
	input_set_capability(input, EV_KEY, KEY_MENU);
	input_set_capability(input, EV_KEY, KEY_HOMEPAGE);
	input_set_capability(input, EV_KEY, KEY_BACK);
	input_set_abs_params(input, ABS_MT_POSITION_X, 0, 1079, 0, 0);
	input_set_abs_params(input, ABS_MT_POSITION_Y, 0, 1919, 0, 0);
	input_set_abs_params(input, ABS_X, 0, 1079, 0, 0);
	input_set_abs_params(input, ABS_Y, 0, 1919, 0, 0);
	input_mt_init_slots(input, NT_MAX_POINTS, 0);

	ret = input_register_device(input);
	if (ret) {
		pr_err("nikel-touch: input_register_device failed: %d\n", ret);
		goto err_input;
	}

	INIT_DELAYED_WORK(&nt->work, nt_poll);
	schedule_delayed_work(&nt->work, msecs_to_jiffies(NT_POLL_MS));

	pr_info("nikel-touch: polled touch registered\n");
	return 0;

err_input:
	input_free_device(input);
err_free:
	kfree(nt);
err_unmap:
	iounmap(nt_gpio);
	return ret;
}

static void __exit nt_exit(void)
{
	struct nikel_touch *nt = nt_dev;

	if (nt) {
		cancel_delayed_work_sync(&nt->work);
		input_unregister_device(nt->input);
		kfree(nt);
	}
	iounmap(nt_gpio);
}

module_init(nt_init);
module_exit(nt_exit);

MODULE_DESCRIPTION("Bit-banged FT5346 touchscreen for nikel");
MODULE_LICENSE("GPL");
