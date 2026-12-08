// SPDX-License-Identifier: GPL-2.0
/*
 * nikel persistent kernel log.
 *
 * The stock 3.18 Android/TWRP kernel maps a 0xe0000-byte pstore region at
 * 0x44410000 ("mediatek,pstore") and lays it out as:
 *
 *   0x44410000  dump/record zones  0xaf000
 *   0x444bf000  console (cprz)     0x10000   <- we write here
 *   0x444cf000  boot console       0x10000
 *   0x444df000  ftrace             0x1000
 *   0x444e0000  pmsg               0x10000
 *
 * Each zone is a standard persistent_ram buffer:
 *
 *   struct { u32 sig; u32 start; u32 size; u8 data[]; }
 *
 * with sig == PERSISTENT_RAM_SIG (0x43474244) for the console zone.  At boot
 * the 3.18 kernel finds our buffer, snapshots it with persistent_ram_save_old()
 * and exposes it as /sys/fs/pstore/console-ramoops.
 *
 * That gives a persistent log channel that needs neither the display nor eMMC.
 * The buffer lives in reserved System RAM, so it is reached through the linear
 * map (ioremap() refuses RAM) and cleaned to the point of coherency after each
 * write so it survives a warm reset.
 */

#include <asm/cacheflush.h>
#include <linux/console.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/string.h>

#define NIKEL_LOG_PADDR	0x444bf000UL
#define NIKEL_LOG_SIZE	0x10000UL
#define NIKEL_LOG_SIG	0x43474244U	/* "DBGC" ^ 0 == console zone */
#define NIKEL_LOG_HDR	16UL
#define NIKEL_LOG_CAP	(NIKEL_LOG_SIZE - NIKEL_LOG_HDR)

static u8 *nikel_log;

/* Clean only the touched bytes; cleaning the whole 64 KiB zone on every
 * console write added milliseconds of latency and perturbed the MMC bring-up.
 */
static void nikel_log_flush(void *from, size_t len)
{
	unsigned long s = (unsigned long)from & ~63UL;
	unsigned long e = ((unsigned long)from + len + 63) & ~63UL;

	if (e > s)
		dcache_clean_poc(s, e);
}

static void nikel_log_write(struct console *con, const char *s,
			    unsigned int count)
{
	u8 *data;
	u32 used, drop;

	if (!nikel_log || !count)
		return;

	data = nikel_log + NIKEL_LOG_HDR;

	if (count >= NIKEL_LOG_CAP) {
		s += count - NIKEL_LOG_CAP;
		count = NIKEL_LOG_CAP;
		used = 0;
	} else {
		used = *(u32 *)(nikel_log + 8);
		if (used > NIKEL_LOG_CAP)
			used = 0;
	}

	/* Keep the buffer contiguous from offset 0 so the 3.18
	 * persistent_ram_save_old() copy is trivially correct.
	 */
	if (used + count > NIKEL_LOG_CAP) {
		drop = used + count - NIKEL_LOG_CAP;
		memmove(data, data + drop, used - drop);
		used -= drop;
	}

	{
		unsigned int old_used = used;

		memcpy(data + used, s, count);
		used += count;

		*(u32 *)(nikel_log + 4) = 0;		/* start */
		*(u32 *)(nikel_log + 8) = used;		/* size  */
		*(u32 *)(nikel_log + 0) = NIKEL_LOG_SIG;	/* sig   */
		wmb();

		nikel_log_flush(nikel_log, NIKEL_LOG_HDR);
		if (used > old_used)
			nikel_log_flush(data + old_used, used - old_used);
	}
}

static struct console nikel_log_console = {
	.name	= "nikel-log",
	.write	= nikel_log_write,
	.flags	= CON_PRINTBUFFER | CON_ENABLED | CON_ANYTIME,
	.index	= -1,
};

static int __init nikel_log_init(void)
{
	nikel_log = memremap(NIKEL_LOG_PADDR, NIKEL_LOG_SIZE, MEMREMAP_WB);
	if (!nikel_log) {
		pr_err("nikel-log: memremap failed\n");
		return 0;
	}

	/* fresh buffer for this boot */
	*(u32 *)(nikel_log + 0) = NIKEL_LOG_SIG;
	*(u32 *)(nikel_log + 4) = 0;
	*(u32 *)(nikel_log + 8) = 0;
	nikel_log_flush(nikel_log, NIKEL_LOG_HDR);

	register_console(&nikel_log_console);

	return 0;
}
early_initcall(nikel_log_init);
