/*
 * nikel first-stage probe init.
 *
 * Freestanding.  Reports liveness and device presence into the kernel log
 * (which nikel-ramlog mirrors into the persistent pstore console), waits for
 * the asynchronous MMC rescan, and if /dev/mmcblk0p28 (cache) appears, mounts
 * it and writes the kernel log to /cache/nikel.log.
 *
 * Finally resets via /dev/nikel_reset so the next boot of the stock 3.18
 * recovery kernel can expose the persistent log as
 * /sys/fs/pstore/console-ramoops.
 */

typedef long s64;

#define AT_FDCWD        (-100)
#define O_RDONLY        0
#define O_WRONLY        1
#define O_RDWR          2
#define O_CREAT         0100
#define O_TRUNC         01000
#define O_NONBLOCK      04000
#define PROT_RW         3
#define MAP_SHARED      1

#define SYS_read        63
#define SYS_write       64
#define SYS_openat      56
#define SYS_close       57
#define SYS_mkdirat     34
#define SYS_mknodat     33
#define SYS_mount       40
#define SYS_nanosleep   101
#define SYS_fsync       82
#define SYS_pread64     67
#define SYS_pwrite64    68
#define SYS_mmap        222
#define SYS_clone       220
#define SYS_finit_module 273
#define SYS_delete_module 106
#define SYS_kill        129
#define SYS_symlinkat   36
#define SYS_getdents64  61
#define SYS_syslog      116
#define SYS_unlinkat    35
#define SYS_umount2     39
#define SYS_pivot_root  41
#define SYS_rmdir       84
#define SYS_chroot      51
#define SYS_chdir       49
#define SYS_unshare     97
#define SYS_setns       268
#define SYS_exit        93
#define SYS_execve      221
#define SYS_ioctl       29
#define SYS_fchmodat    53
#define SYS_lseek       62
#define SYS_dup3        24
#define SYS_wait4       260
#ifndef SIGCHLD
#define SIGCHLD         17
#endif
#ifndef CLONE_NEWNS
#define CLONE_NEWNS     0x00020000
#endif

#ifndef AT_REMOVEDIR
#define AT_REMOVEDIR    0x200
#endif

static inline s64 sc1(long n, long a)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
	return x0;
}

static inline s64 sc2(long n, long a, long b)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1) : "memory");
	return x0;
}

static inline s64 sc3(long n, long a, long b, long c)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
	return x0;
}

static inline s64 sc4(long n, long a, long b, long c, long d)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
	return x0;
}

static inline s64 sc5(long n, long a, long b, long c, long d, long e)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	register long x4 __asm__("x4") = e;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4) : "memory");
	return x0;
}

static inline s64 sc6(long n, long a, long b, long c, long d, long e, long f)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	register long x4 __asm__("x4") = e;
	register long x5 __asm__("x5") = f;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
	return x0;
}

static inline void barrier(void)
{
	__asm__ volatile("dsb sy" ::: "memory");
}

static int slen(const char *s)
{
	int n = 0;
	while (s[n])
		n++;
	return n;
}

static void klog(const char *s)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY, 0);

	if (fd >= 0) {
		sc3(SYS_write, fd, (long)s, slen(s));
		sc1(SYS_close, fd);
	}
}

static int have(const char *path)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);

	if (fd >= 0) {
		sc1(SYS_close, fd);
		return 1;
	}
	return 0;
}

static void sleep_ms(unsigned long ms)
{
	long ts[2];

	ts[0] = ms / 1000;
	ts[1] = (ms % 1000) * 1000000L;
	sc2(SYS_nanosleep, (long)ts, 0);
}

/* Poll for a device node; used to wait for a module's probe to finish. */
static int wait_path(const char *path, unsigned long ms)
{
	unsigned long t;

	for (t = 0; t <= ms; t += 100) {
		if (have(path))
			return 0;
		sleep_ms(100);
	}
	return -1;
}

static char logbuf[65536];

static volatile unsigned int *spm;

static unsigned long slurp_kmsg(void)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg",
		      O_RDONLY | O_NONBLOCK, 0);
	unsigned long total = 0;

	if (fd < 0)
		return 0;

	for (;;) {
		long n = sc3(SYS_read, fd, (long)(logbuf + total),
			     sizeof(logbuf) - total);

		if (n <= 0)
			break;
		total += n;
		if (total >= sizeof(logbuf))
			break;
	}
	sc1(SYS_close, fd);
	return total;
}

/* Append/refresh the raw log on /cache (mmcblk0p28, no filesystem). */
static void write_cache_log(void)
{
	static const char hdr[] = "NIKELGKI1 nikel /cache raw log\n";
	unsigned long n = slurp_kmsg();
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/mmcblk0p28",
		      O_WRONLY, 0);

	if (fd < 0) {
		klog("nikel-init: /cache open FAILED\n");
		return;
	}
	sc3(SYS_write, fd, (long)hdr, sizeof(hdr) - 1);
	sc3(SYS_write, fd, (long)logbuf, n);
	sc1(SYS_fsync, fd);
	sc1(SYS_close, fd);
	klog("nikel-init: /cache raw log written\n");
}


static volatile unsigned int *map_phys(unsigned long pa)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/mem", 2 /*O_RDWR*/, 0);
	long p;

	if (fd < 0)
		return 0;
	p = sc6(SYS_mmap, 0, 0x1000, PROT_RW, MAP_SHARED, fd, pa);
	sc1(SYS_close, fd);
	if (p < 0)
		return 0;
	return (volatile unsigned int *)p;
}

static void klog_hex(const char *pfx, unsigned int v)
{
	static const char hx[] = "0123456789abcdef";
	char b[96];
	int i = 0, sh;
	long fd;

	while (*pfx && i < 80)
		b[i++] = *pfx++;
	b[i++] = '0';
	b[i++] = 'x';
	for (sh = 28; sh >= 0; sh -= 4)
		b[i++] = hx[(v >> sh) & 0xf];
	b[i++] = '\n';
	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY, 0);
	if (fd >= 0) {
		sc3(SYS_write, fd, (long)b, i);
		sc1(SYS_close, fd);
	}
}

static void klogs(const char *a, const char *b)
{
	char out[160];
	int i = 0;

	while (*a && i < 140)
		out[i++] = *a++;
	while (*b && i < 158)
		out[i++] = *b++;
	out[i++] = '\n';
	{
		long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY, 0);

		if (fd >= 0) {
			sc3(SYS_write, fd, (long)out, i);
			sc1(SYS_close, fd);
		}
	}
}

static int write_str(const char *path, const char *val)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_WRONLY, 0);
	long n;

	if (fd < 0)
		return (int)fd;
	n = sc3(SYS_write, fd, (long)val, slen(val));
	sc1(SYS_close, fd);
	return (int)n;
}

static int load_module(const char *path)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);
	long rc;

	if (fd < 0)
		return (int)fd;
	rc = sc3(SYS_finit_module, fd, (long)"", 0);
	sc1(SYS_close, fd);
	return (int)rc;
}

static int read_str(const char *path, char *buf, int len)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);
	long n;

	if (fd < 0)
		return -1;
	n = sc3(SYS_read, fd, (long)buf, len - 1);
	sc1(SYS_close, fd);
	if (n < 0)
		return -1;
	buf[n] = 0;
	return (int)n;
}

/* ------------------------------------------------------------------ *
 * DA9214 VPROC buck probe (bit-banged I2C on GPIO151/152).
 *
 * The A72 cluster's rail is an external Dialog DA9214 at I2C address 0x68.
 * There is no vendor partition and the mainline pinctrl binding does not
 * match this DTB, so drive the two GPIOs directly here (ramdisk userspace).
 * This first step is READ-ONLY: just prove the chip answers.
 * ------------------------------------------------------------------ */

#define I2C_SCL		151
#define I2C_SDA		152
#define VP_DELAY	600

static volatile unsigned int *gpio;

static volatile unsigned int *gpioreg(unsigned int off)
{
	return (volatile unsigned int *)((char *)gpio + off);
}

static void gpio_mode(unsigned int pin, unsigned int mode)
{
	volatile unsigned int *r = gpioreg(0x300 + 0x10 * (pin / 8));
	unsigned int sh = (pin % 8) * 4;

	*r = (*r & ~(0xfu << sh)) | ((mode & 0xf) << sh);
}

static void gpio_dir(unsigned int pin, int out)
{
	volatile unsigned int *r = gpioreg(0x000 + 0x10 * (pin / 32));

	if (out)
		*r |= 1u << (pin % 32);
	else
		*r &= ~(1u << (pin % 32));
}

static void gpio_set(unsigned int pin, unsigned int v)
{
	volatile unsigned int *r = gpioreg(0x100 + 0x10 * (pin / 32));

	if (v)
		*r |= 1u << (pin % 32);
	else
		*r &= ~(1u << (pin % 32));
}

static unsigned int gpio_get(unsigned int pin)
{
	volatile unsigned int *r = gpioreg(0x200 + 0x10 * (pin / 32));

	return (*r >> (pin % 32)) & 1;
}

static void bb_delay(void)
{
	volatile int i;

	for (i = 0; i < VP_DELAY; i++)
		;
}

static void scl_set(unsigned int v)
{
	gpio_set(I2C_SCL, v);
	bb_delay();
}

static void sda_set(unsigned int v)
{
	gpio_set(I2C_SDA, v);
	bb_delay();
}

static void sda_release(void)
{
	gpio_dir(I2C_SDA, 0);
	bb_delay();
}

static void sda_drive(void)
{
	gpio_dir(I2C_SDA, 1);
	bb_delay();
}

static void i2c_start(void)
{
	sda_drive();
	sda_set(1);
	scl_set(1);
	sda_set(0);
	scl_set(0);
}

static void i2c_stop(void)
{
	sda_drive();
	sda_set(0);
	scl_set(1);
	sda_set(1);
}

static int i2c_write(unsigned int b)
{
	int i, ack;

	sda_drive();
	for (i = 7; i >= 0; i--) {
		sda_set((b >> i) & 1);
		scl_set(1);
		scl_set(0);
	}
	sda_release();
	scl_set(1);
	ack = gpio_get(I2C_SDA);
	scl_set(0);
	sda_drive();
	return ack;
}

static unsigned int i2c_read(int nack)
{
	unsigned int v = 0;
	int i;

	sda_release();
	for (i = 0; i < 8; i++) {
		scl_set(1);
		v = (v << 1) | gpio_get(I2C_SDA);
		scl_set(0);
	}
	sda_drive();
	sda_set(nack ? 1 : 0);
	scl_set(1);
	scl_set(0);
	sda_set(1);
	return v;
}

/* returns 0 and the byte on success, negative on a NAK */
static int da9214_read(unsigned int reg, unsigned int *val)
{
	i2c_start();
	if (i2c_write(0xd0)) {
		i2c_stop();
		return -1;
	}
	if (i2c_write(reg)) {
		i2c_stop();
		return -2;
	}
	i2c_start();
	if (i2c_write(0xd1)) {
		i2c_stop();
		return -3;
	}
	*val = i2c_read(1);
	i2c_stop();
	return 0;
}

static void da9214_probe(void)
{
	static const struct {
		unsigned int reg;
		const char *name;
	} regs[] = {
		{ 0x00, "PAGE_CON" },
		{ 0x50, "STATUS_A" },
		{ 0x51, "STATUS_B" },
		{ 0x5d, "BUCKA_CONT" },
		{ 0x5e, "BUCKB_CONT" },
		{ 0xd9, "VBUCKB" },
	};

	unsigned int i;

	gpio = map_phys(0x10005000UL);
	if (!gpio) {
		klog("nikel-vproc: GPIO map failed\n");
		return;
	}

	/* vendor da9214_gpio_default: GPIO61 low */
	gpio_mode(61, 0);
	gpio_dir(61, 1);
	gpio_set(61, 0);
	gpio_mode(I2C_SCL, 0);
	gpio_mode(I2C_SDA, 0);
	gpio_dir(I2C_SCL, 1);
	gpio_dir(I2C_SDA, 1);
	gpio_set(I2C_SCL, 1);
	gpio_set(I2C_SDA, 1);
	bb_delay();
	bb_delay();

	klog("nikel-vproc: DA9214 probe (read-only)\n");
	for (i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
		unsigned int v = 0;
		int rc = da9214_read(regs[i].reg, &v);

		if (rc)
			klog_hex(regs[i].name, 0xdead0000u | (unsigned int)-rc);
		else
			klog_hex(regs[i].name, v);
	}
}

/* write one DA9214 register (returns 0 on ACK) */
static int da9214_write(unsigned int reg, unsigned int val)
{
	int rc;

	i2c_start();
	if (i2c_write(0xd0)) {
		i2c_stop();
		return -1;
	}
	rc = i2c_write(reg);
	if (!rc)
		rc = i2c_write(val);
	i2c_stop();
	return rc;
}

static long failsafe_pid = -1;

static void arm_failsafe(unsigned long ms)
{
	long pid = sc5(SYS_clone, 17 /*SIGCHLD*/, 0, 0, 0, 0);

	failsafe_pid = pid;
	if (pid == 0) {
		long fd;

		sleep_ms(ms);
		klog("nikel-a72: FAILSAFE reset\n");
		fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/nikel_reset",
			 O_WRONLY, 0);
		if (fd >= 0) {
			sc3(SYS_write, fd, (long)"1", 1);
			sc1(SYS_close, fd);
		}
		for (;;)
			sleep_ms(30000);
	}
}

/* Boot-wide failsafe: a wedged module/probe must not become a
 * hung_task panic (or a silent forever-hang).  Reset via the PMIC path
 * once, well after a healthy first stage has handed off. */
static long boot_failsafe_pid = -1;

static void boot_failsafe_arm(unsigned long ms)
{
	long pid = sc5(SYS_clone, 17 /*SIGCHLD*/, 0, 0, 0, 0);

	boot_failsafe_pid = pid;
	if (pid == 0) {
		long fd;

		sleep_ms(ms);
		klog("nikel-init: BOOT FAILSAFE reset\n");
		fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/nikel_reset",
			 O_WRONLY, 0);
		if (fd >= 0) {
			sc3(SYS_write, fd, (long)"1", 1);
			sc1(SYS_close, fd);
		}
		for (;;)
			sleep_ms(30000);
	}
}

static void boot_failsafe_cancel(void)
{
	if (boot_failsafe_pid > 0) {
		sc2(SYS_kill, boot_failsafe_pid, 9);
		boot_failsafe_pid = -1;
	}
}

/* Stop mtk-wdt before the long eMMC polls.  nowayout=0, so the magic
 * close disables it; watchdogd re-arms it in second stage. */
static int wdt_disabled;

/* Set as soon as Android's root is being prepared.  The eMMC host must not
 * be unbound or rescanned after this point: a late unbind runs device
 * release (mmc_host_classdev_release -> wakeup_source_remove ->
 * synchronize_srcu) while block I/O may still be in flight, and can tear
 * the host out from under Android.  Recovery is only meaningful before the
 * first mount, so lock it out permanently afterwards. */
static int android_handoff;
static int mmc_host_cycled;

static void watchdog_disable(void)
{
	long wfd;

	if (wdt_disabled)
		return;
	wfd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/watchdog", O_WRONLY, 0);
	if (wfd >= 0) {
		sc3(SYS_write, wfd, (long)"V", 1);
		sc1(SYS_close, wfd);
		wdt_disabled = 1;
		klog("nikel-init: watchdog stopped for first stage\n");
	} else {
		klog_hex("nikel-init: watchdog open rc=", (unsigned int)wfd);
	}
}

/*
 * mmc_rescan() scans a non-removable card exactly once.  If the kexec
 * handoff leaves an unexpected controller/card state, that single scan can
 * fail and the core never retries, so the boot silently loses eMMC.
 * Cycle the msdc0 platform driver to force a fresh probe: msdc_drv_remove()
 * quiesces the old host and a bind re-runs msdc_init_hw() plus one new scan.
 * Bounded (two cycles) so a genuinely absent card cannot stall the boot.
 */
static void mmc_wait_rescan(void)
{
	int attempt;
	int t;

	/* Never cycle the eMMC host after Android's root is being prepared,
	 * and never more than once per boot.  The scan retry only exists for
	 * the kexec handoff; it is not an error-recovery mechanism. */
	if (android_handoff || mmc_host_cycled) {
		klog("nikel-init: mmc recovery vetoed (Android handoff)\n");
		return;
	}

	for (attempt = 0; attempt < 3; attempt++) {
		int ticks = attempt ? 20 : 30;	/* 4 s, first attempt 6 s */

		for (t = 0; t < ticks; t++) {
			if (have("/dev/mmcblk0"))
				return;
			sleep_ms(200);
		}
		if (attempt == 2)
			break;
		klog_hex("nikel-init: mmc recovery attempt=", attempt + 1);
		mmc_host_cycled = 1;
		write_str("/sys/bus/platform/drivers/mtk-msdc/unbind",
			  "11230000.msdc0");
		sleep_ms(300);
		write_str("/sys/bus/platform/drivers/mtk-msdc/bind",
			  "11230000.msdc0");
		sleep_ms(500);
	}
}

static void hotplug_cpu(int cpu)
{
	char path[64];
	const char *p = "/sys/devices/system/cpu/cpu";
	int i = 0, n = cpu;
	long fd;

	while (*p)
		path[i++] = *p++;
	if (n >= 10) {
		path[i++] = '0' + (n / 10);
		n %= 10;
	}
	path[i++] = '0' + n;
	{
		const char *s = "/online";

		while (*s)
			path[i++] = *s++;
	}
	path[i] = 0;
	klogs("nikel-a72: hotplug -> ", path);

	fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_WRONLY, 0);
	if (fd < 0) {
		klog("nikel-a72: online open FAILED\n");
		return;
	}
	sc3(SYS_write, fd, (long)"1", 1);
	sc1(SYS_close, fd);
}

static int cpu_online(int cpu)
{
	char path[64];
	const char *p = "/sys/devices/system/cpu/cpu";
	char buf[8];
	int i = 0, n = cpu;

	while (*p)
		path[i++] = *p++;
	if (n >= 10) {
		path[i++] = '0' + (n / 10);
		n %= 10;
	}
	path[i++] = '0' + n;
	{
		const char *s = "/online";

		while (*s)
			path[i++] = *s++;
	}
	path[i] = 0;
	if (read_str(path, buf, sizeof(buf)) <= 0)
		return 0;
	return buf[0] == '1';
}

static void log_online(const char *tag)
{
	char buf[64];

	if (read_str("/sys/devices/system/cpu/online", buf, sizeof(buf)) > 0)
		klogs(tag, buf);
}

static void a72_experiment(void)
{
	unsigned int v = 0;
	volatile unsigned int *wdt, *idvfs;
	int rc;

	arm_failsafe(20000);

	gpio = map_phys(0x10005000UL);
	spm = map_phys(0x10006000UL);
	wdt = map_phys(0x10007000UL);
	idvfs = map_phys(0x10222000UL);

	/* prepare the bus + GPIO61 the way the vendor pinctrl state does */
	if (gpio) {
		gpio_mode(61, 0);
		gpio_dir(61, 1);
		gpio_set(61, 0);
		gpio_mode(I2C_SCL, 0);
		gpio_mode(I2C_SDA, 0);
		gpio_dir(I2C_SCL, 1);
		gpio_dir(I2C_SDA, 1);
		gpio_set(I2C_SCL, 1);
		gpio_set(I2C_SDA, 1);
		bb_delay();
		bb_delay();
	}

	da9214_probe();

	/* 1. SPM 0x218[0] */
	if (spm) {
		spm[0x218 / 4] |= 0x1u;
		klog_hex("nikel-a72: SPM 0x218 = ", spm[0x218 / 4]);
	}

	/* 2. IDVFS dummy read (wake the block) */
	if (idvfs)
		klog_hex("nikel-a72: IDVFS 0x4a0 = ", idvfs[0x4a0 / 4]);

	/* 3. latch PWRAP SPI reset through the top-RGU (vendor does this
	 *    around the buck change)
	 */
	if (wdt) {
		unsigned int r = wdt[0x18 / 4];

		klog_hex("nikel-a72: WDT SWSYSRST before = ", r);
		wdt[0x18 / 4] = r | 0x88000000u | 0x800u;
		klog_hex("nikel-a72: WDT SWSYSRST latch  = ", wdt[0x18 / 4]);
	}

	/* 4. enable BUCK B (VPROC); VBUCKB is already 1.0 V */
	rc = da9214_write(0x5e, 0x01);
	klog_hex("nikel-a72: BUCKB enable rc=", (unsigned int)-rc);
	rc = da9214_read(0x5e, &v);
	if (!rc)
		klog_hex("nikel-a72: BUCKB_CONT now=", v);
	sleep_ms(2);		/* vendor udelay(1000) */

	/* 5. EXT_BUCK_ISO */
	if (spm) {
		v = spm[0x290 / 4];
		klog_hex("nikel-a72: SPM 0x290 before = ", v);
		spm[0x290 / 4] = v & ~0x3u;
		klog_hex("nikel-a72: SPM 0x290 after  = ", spm[0x290 / 4]);
	}

	/* 6. unlatch PWRAP SPI reset */
	if (wdt) {
		unsigned int r = wdt[0x18 / 4];

		wdt[0x18 / 4] = (r & ~0x800u) | 0x88000000u;
		klog_hex("nikel-a72: WDT SWSYSRST unlatch= ", wdt[0x18 / 4]);
	}
	sleep_ms(2);

	/* 7. ATF-only SRAM LDO: tiny module from the ramdisk */
	{
		int mrc = load_module("/lib/modules/nikel_vproc.ko");

		klog_hex("nikel-a72: finit_module rc=", (unsigned int)-mrc);
		if (!mrc) {
			int wrc = write_str("/sys/kernel/nikel-vproc/sram_ldo",
					    "110000");

			klog_hex("nikel-a72: SRAM LDO write rc=",
				 (unsigned int)wrc);
		}
	}

	/* 8. bring the A72 cores online through standard hotplug */
	log_online("nikel-a72: online before = ");
	hotplug_cpu(8);
	log_online("nikel-a72: online after8 = ");
	hotplug_cpu(9);
	log_online("nikel-a72: online after9 = ");

	sleep_ms(3000);
	log_online("nikel-a72: online final  = ");

	if (cpu_online(8) && cpu_online(9)) {
		klog("nikel-a72: all 10 CPUs online, failsafe cancelled\n");
		if (failsafe_pid > 0)
			sc2(SYS_kill, failsafe_pid, 9);
	} else {
		klog("nikel-a72: A72 bring-up incomplete\n");
	}
}

/* Record the CPU topology and cluster power status.
 *
 * Safe MMIO reads only: 0x10006000 is the SPM (sleep controller) block and
 * 0x180/0x184 are its PWR_STATUS registers (same offsets the upstream
 * mtk-scpsys driver uses for MT6797).
 */
static void cpu_status(void)
{
	char buf[64];

	if (read_str("/sys/devices/system/cpu/online", buf, sizeof(buf)) > 0)
		klogs("nikel-cpu: online  = ", buf);
	if (read_str("/sys/devices/system/cpu/present", buf, sizeof(buf)) > 0)
		klogs("nikel-cpu: present = ", buf);
	if (read_str("/sys/devices/system/cpu/possible", buf, sizeof(buf)) > 0)
		klogs("nikel-cpu: possible= ", buf);

	spm = map_phys(0x10006000UL);
	if (spm) {
		klog_hex("nikel-cpu: SPM_PWR_STATUS     =", spm[0x180 / 4]);
		klog_hex("nikel-cpu: SPM_PWR_STATUS_2ND =", spm[0x184 / 4]);
	} else {
		klog("nikel-cpu: SPM map failed\n");
	}
}

/* ------------------------------------------------------------------ *
 * Continuous raw log on /cache (mmcblk0p28, no filesystem).
 *
 * Append-only, 512-byte aligned records.  A v2 header lets a later boot
 * find the end and keep appending, so the log survives resets and grows
 * across boots.  Writes are small and paced (2 s) to keep the FIFO/PIO
 * mmc path happy.
 * ------------------------------------------------------------------ */

static long cache_fd = -1;
static long kmsg_fd = -1;
static long gser_fd = -1;
static unsigned long cache_off;

static int cache_open_append(void)
{
	static const char hdr[] = "NIKELGKI3 nikel /cache raw log v3\n";
	char blk[512];
	int i;

	cache_fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/mmcblk0p28",
		       2 /*O_RDWR*/, 0);
	if (cache_fd < 0)
		return -1;

	for (i = 0; i < 512; i++)
		blk[i] = 0;
	for (i = 0; hdr[i]; i++)
		blk[i] = hdr[i];
	if (sc4(SYS_pwrite64, cache_fd, (long)blk, 512, 0) != 512)
		return -1;
	sc1(SYS_fsync, cache_fd);
	cache_off = 512;
	return 0;
}

static int cache_append(const char *buf, int len)
{
	static char out[8192 + 512];
	int total = (len + 511) & ~511;
	int i;

	if (total > (int)sizeof(out))
		return -1;

	/* one aligned, sequential pwrite; no second write per record */
	for (i = 0; i < len; i++)
		out[i] = buf[i];
	for (; i < total; i++)
		out[i] = '\n';

	if (sc4(SYS_pwrite64, cache_fd, (long)out, total, cache_off) != total)
		return -1;
	sc1(SYS_fsync, cache_fd);
	cache_off += total;
	return 0;
}

static int kmsg_pull(char *out, int max)
{
	int total = 0;

	if (kmsg_fd < 0)
		return 0;
	while (total + 1024 < max) {
		long n = sc3(SYS_read, kmsg_fd, (long)(out + total),
			     max - total);

		if (n <= 0)
			break;
		total += n;
	}
	return total;
}

/* push the current kmsg backlog into /cache (used around the USB stage) */
static void cache_flush_kmsg(void)
{
	static char b[8192];
	int n;

	if (cache_fd < 0)
		return;
	sleep_ms(400);
	n = kmsg_pull(b, sizeof(b) - 512);
	if (n > 0)
		cache_append(b, n);
}






/* Write the whole buffer to a non-blocking tty, retrying partial writes. */
static int write_all(long fd, const char *buf, int len)
{
	int off = 0, spins = 0;
	long w;
	int chunk;

	while (off < len) {
		chunk = len - off;
		if (chunk > 512)
			chunk = 512;
		w = sc3(SYS_write, fd, (long)(buf + off), chunk);
		if (w > 0) {
			off += (int)w;
			spins = 0;
			sleep_ms(2);
			continue;
		}
		if (w == -11 || w == -4 || w == 0) {
			if (++spins > 400)
				return -1;
			sleep_ms(5);
			continue;
		}
		return -1;
	}
	return 0;
}

static char kring[4096];
static int krlen;

static void ring_add(const char *buf, int n)
{
	int i, drop;

	if (n >= (int)sizeof(kring)) {
		for (i = 0; i < (int)sizeof(kring); i++)
			kring[i] = buf[n - sizeof(kring) + i];
		krlen = sizeof(kring);
		return;
	}
	if (krlen + n > (int)sizeof(kring)) {
		drop = krlen + n - (int)sizeof(kring);
		for (i = 0; i < krlen - drop; i++)
			kring[i] = kring[i + drop];
		krlen -= drop;
	}
	for (i = 0; i < n; i++)
		kring[krlen + i] = buf[i];
	krlen += n;
}

static char *app(char *p, const char *s);
static char *appnum(char *p, int v);
static int str_has(const char *h, const char *n);

/* Dump init/apexd/ueventd blocking state to p28 +2 MiB. */
static void proc_dump(void)
{
	static char out[4096];
	char path[40], comm[32], txt[768];
	char *p = out;
	int pid, n;

	p = app(p, "=== nikel proc dump ===\n");
	for (pid = 1; pid <= 512; pid++) {
		char *q;

		q = app(path, "/proc/"); q = appnum(q, pid); q = app(q, "/comm");
		*q = 0;
		n = read_str(path, comm, sizeof(comm) - 1);
		if (n <= 0)
			continue;
		comm[n] = 0;
		if (pid != 1 && !str_has(comm, "apexd") &&
		    !str_has(comm, "ueventd") && !str_has(comm, "init"))
			continue;
		if ((p - out) > (int)sizeof(out) - 900)
			break;
		p = app(p, "--- "); p = app(p, comm);
		p = app(p, " pid "); p = appnum(p, pid); p = app(p, "\n");

		q = app(path, "/proc/"); q = appnum(q, pid); q = app(q, "/wchan");
		*q = 0;
		n = read_str(path, txt, sizeof(txt) - 1);
		if (n > 0) { txt[n] = 0; p = app(p, "wchan: "); p = app(p, txt); p = app(p, "\n"); }

		q = app(path, "/proc/"); q = appnum(q, pid); q = app(q, "/syscall");
		*q = 0;
		n = read_str(path, txt, sizeof(txt) - 1);
		if (n > 0) { txt[n] = 0; p = app(p, "syscall: "); p = app(p, txt); p = app(p, "\n"); }

		q = app(path, "/proc/"); q = appnum(q, pid); q = app(q, "/stack");
		*q = 0;
		n = read_str(path, txt, sizeof(txt) - 1);
		if (n > 0) { txt[n] = 0; p = app(p, "stack: "); p = app(p, txt); p = app(p, "\n"); }
	}
	ring_add(out, (int)(p - out));
}


/* Reopen /dev/kmsg and push the whole retained kernel log to the console.
 * Called periodically so a host that opens /dev/ttyACM0 late still sees the
 * complete boot log (the previous code only mirrored new messages).
 */
static void gser_replay(void)
{
	static char b[8192];
	static char ring[4096];
	static const char hdr[] = "\r\n=== nikel kmsg tail ===\r\n";
	long n, i;
	int rlen = 0;

	if (gser_fd < 0)
		return;
	if (kmsg_fd >= 0)
		sc1(SYS_close, kmsg_fd);
	kmsg_fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg",
		      O_RDONLY | O_NONBLOCK, 0);
	if (kmsg_fd < 0)
		return;

	/* Keep only the newest 4 KiB: the host tty reliably delivers about that
	 * much before its ACM endpoint stalls, and the tail is what matters. */
	while ((n = kmsg_pull(b, sizeof(b) - 64)) > 0) {
		if (n >= (long)sizeof(ring)) {
			for (i = 0; i < (long)sizeof(ring); i++)
				ring[i] = b[n - sizeof(ring) + i];
			rlen = sizeof(ring);
		} else {
			if (rlen + n > (long)sizeof(ring)) {
				int drop = rlen + (int)n - (int)sizeof(ring);
				for (i = 0; i < rlen - drop; i++)
					ring[i] = ring[i + drop];
				rlen -= drop;
			}
			for (i = 0; i < n; i++)
				ring[rlen + i] = b[i];
			rlen += (int)n;
		}
	}
	if (rlen > 0) {
		for (i = 0; i < rlen; i++)
			kring[i] = ring[i];
		krlen = rlen;
	}
	write_all(gser_fd, hdr, sizeof(hdr) - 1);
	if (rlen > 0)
		write_all(gser_fd, ring, rlen);
}

/* Optional USB CDC-ACM console: mirror the log to /dev/ttyGS0 and echo
 * host lines back into the kernel log.  Dormant until a UDC + ACM gadget
 * has created the device node.
 */
static void gser_service(const char *buf, int len)
{
	static const char banner[] = "\r\nGSER OPEN\r\n";
	static int ready;
	char in[256];
	long n, w;

	/* Re-open until the host has actually configured ACM and writes work. */
	if (gser_fd >= 0 && !ready) {
		w = write_all(gser_fd, banner, sizeof(banner) - 1);
		if ((long)w < 0) {
			sc1(SYS_close, gser_fd);
			gser_fd = -1;
			klog_hex("nikel-log: ttyGS0 write rc=", (unsigned int)w);
		}
	}
	if (gser_fd < 0) {
		if (!have("/dev/ttyGS0"))
			return;
		gser_fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/ttyGS0",
			      2 | O_NONBLOCK, 0);
		if (gser_fd < 0)
			return;
		w = write_all(gser_fd, banner, sizeof(banner) - 1);
		if ((long)w < 0) {
			sc1(SYS_close, gser_fd);
			gser_fd = -1;
			return;
		}
	}
	if (!ready) {
		ready = 1;
		if (failsafe_pid > 0) {
			sc2(SYS_kill, failsafe_pid, 9);
			failsafe_pid = -1;
			klog("nikel-log: failsafe cancelled (console up)\n");
		}
		klog("nikel-log: ttyGS0 mirror active\n");
	}

	if (len > 0) {
		if (write_all(gser_fd, buf, len) < 0) {
			sc1(SYS_close, gser_fd);
			gser_fd = -1;
			ready = 0;
			return;
		}
	}

	n = sc3(SYS_read, gser_fd, (long)in, sizeof(in) - 1);
	if (n > 0) {
		write_all(gser_fd, in, (int)n);	/* echo back */
		in[n] = 0;
		klogs("nikel-usb: ", in);
	}
}

/* ------------------------------------------------------------------ *
 * USB gadget console (MTU3 + configfs ACM).
 * ------------------------------------------------------------------ */

static int write_cfg(const char *path, const char *val)
{
	char buf[160];
	int i = 0;
	long fd, n;

	while (*val && i < 150)
		buf[i++] = *val++;
	buf[i++] = '\n';
	fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_WRONLY, 0);
	if (fd < 0)
		return (int)fd;
	n = sc3(SYS_write, fd, (long)buf, i);
	sc1(SYS_close, fd);
	return (int)n;
}

static int udc_name(char *out, int max)
{
	char buf[1024];
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/sys/class/udc", O_RDONLY, 0);
	long n, off = 0;

	if (fd < 0)
		return 0;
	n = sc3(SYS_getdents64, fd, (long)buf, sizeof(buf));
	sc1(SYS_close, fd);
	if (n <= 0)
		return 0;

	while (off + 19 <= n) {
		unsigned short reclen = *(unsigned short *)(buf + off + 16);
		char *name = buf + off + 19;

		if (reclen == 0)
			break;
		if (name[0] != '.') {
			int i = 0;

			while (name[i] && i < max - 1) {
				out[i] = name[i];
				i++;
			}
			out[i] = 0;
			return i > 0;
		}
		off += reclen;
	}
	return 0;
}

#define MKDIRCFG(p) sc3(SYS_mkdirat, AT_FDCWD, (long)(p), 0755)
#define GADGET "/sys/kernel/config/usb_gadget/g1"

static void gadget_setup(void)
{
	char udc[64];
	int rc;

	MKDIRCFG("/sys/kernel/config");
	sc5(SYS_mount, (long)"configfs", (long)"/sys/kernel/config",
	    (long)"configfs", 0, 0);

	MKDIRCFG(GADGET);
	write_cfg(GADGET "/idVendor", "0x18d1");
	write_cfg(GADGET "/idProduct", "0x4ee2");
	write_cfg(GADGET "/bcdUSB", "0x0200");
	write_cfg(GADGET "/bcdDevice", "0x0100");
	MKDIRCFG(GADGET "/strings/0x409");
	write_cfg(GADGET "/strings/0x409/serialnumber", "nikel-6.6");
	write_cfg(GADGET "/strings/0x409/manufacturer", "nikel");
	write_cfg(GADGET "/strings/0x409/product", "nikel console");
	/* Use the stock Android layout (configs/b.1, ffs.adb linked as f1 by
	 * init.usb.configfs.rc) so the platform's own system-rc property
	 * triggers can manage the gadget.  The vendor rc supplies
	 * sys.usb.controller/configfs/config=adb and mounts functionfs before
	 * starting adbd; adbd then sets sys.usb.ffs.ready=1, which makes
	 * init.usb.configfs.rc link ffs.adb into b.1/f1 and bind the UDC. */
	MKDIRCFG(GADGET "/configs/b.1");
	MKDIRCFG(GADGET "/configs/b.1/strings/0x409");
	write_cfg(GADGET "/configs/b.1/strings/0x409/configuration", "adb");
	write_cfg(GADGET "/configs/b.1/MaxPower", "250");
	MKDIRCFG(GADGET "/functions/ffs.adb");

	if (udc_name(udc, sizeof(udc)))
		klogs("nikel-gadget: udc = ", udc);
	else {
		for (rc = 0; "11271000.usb"[rc]; rc++)
			udc[rc] = "11271000.usb"[rc];
		udc[rc] = 0;
		klog("nikel-gadget: udc fallback 11271000.usb\n");
	}
	klog("nikel-gadget: UDC bind deferred to sys.usb.ffs.ready=1\n");
}

static int usb_stage_done;
static int usb_active;
static int console_child;
static long console_pid;

static void gser_keepalive(void)
{
	static const char msg[] = "\r\nNIKEL console ready\r\n";
	long r;

	if (gser_fd < 0)
		return;
	r = write_all(gser_fd, msg, sizeof(msg) - 1);
	if ((long)r < 0)
		klog_hex("nikel-log: gser write rc=", (unsigned int)r);
}

static void usb_stage(void)
{
	int rc;

	if (usb_stage_done)
		return;
	usb_stage_done = 1;

	klog("nikel-pmic: loading mtk-pmic-wrap.ko\n");
	rc = load_module("/lib/modules/mtk-pmic-wrap.ko");
	klog_hex("nikel-pmic: pwrap module rc=", (unsigned int)-rc);
	cache_flush_kmsg();

	klog("nikel-pmic: loading mt6351-usb.ko\n");
	rc = load_module("/lib/modules/mt6351-usb.ko");
	klog_hex("nikel-pmic: regulator module rc=", (unsigned int)-rc);
	cache_flush_kmsg();

	klog("nikel-usb: loading phy-mtk-tphy.ko\n");
	rc = load_module("/lib/modules/phy-mtk-tphy.ko");
	klog_hex("nikel-usb: phy module rc=", (unsigned int)-rc);
	cache_flush_kmsg();

	klog("nikel-usb: loading mtu3.ko\n");
	rc = load_module("/lib/modules/mtu3.ko");
	klog_hex("nikel-usb: mtu3 module rc=", (unsigned int)-rc);
	cache_flush_kmsg();

	gadget_setup();
	usb_active = 1;
}

static void logger_run(unsigned long seconds)
{
	char buf[8192];
	unsigned long t = 0;
	int n;

	if (console_child) {
		for (;;)
			sleep_ms(30000);
	}
	if (cache_open_append() < 0) {
		klog("nikel-log: /cache open FAILED\n");
		return;
	}
	kmsg_fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg",
		      O_RDONLY | O_NONBLOCK, 0);
	if (kmsg_fd < 0) {
		klog("nikel-log: /dev/kmsg open FAILED\n");
		return;
	}
	klog("nikel-log: streaming logger started\n");

	/* bound the test even if an mmc write wedges */
	arm_failsafe(60000);

	while (t < seconds) {
		n = kmsg_pull(buf, sizeof(buf) - 512);
		if (n > 0) {
			if (!console_child)
				gser_service(buf, n);
			if (!usb_active && cache_append(buf, n) < 0) {
				klog("nikel-log: append FAILED\n");
				break;
			}
			continue;
		}

		/* boot log is on /cache now: bring up USB from the ramdisk */
		usb_stage();
		if (!console_child) {
			gser_service(0, 0);
			if (usb_active && (t % 2) == 0)
				gser_keepalive();
		}
		if ((t % 10) == 0) {
			klog("nikel-log: alive\n");
			log_online("nikel-log: online = ");
		}
		sleep_ms(1000);
		t++;
	}

	klog("nikel-log: streaming logger done\n");
	sleep_ms(100);
	n = kmsg_pull(buf, sizeof(buf) - 512);
	if (n > 0 && !usb_active)
		cache_append(buf, n);
	sleep_ms(1000);
	if (failsafe_pid > 0)
		sc2(SYS_kill, failsafe_pid, 9);
}


/* ------------------------------------------------------------------ *
 * GSI handoff
 *
 * The supplied GSI is a system-as-root ext4 image. We mount it through a
 * volatile overlay (so the ROM stays byte-identical), populate /vendor from
 * the ramdisk, then exec the GSI's own selinux_setup (which loads the policy
 * and re-execs second_stage).
 * ------------------------------------------------------------------ */

#define MS_RDONLY	1
#define MS_NOSUID	2
#define MS_NODEV	4
#define MS_NOEXEC	8
#define MS_NOATIME	1024
#define MS_BIND		4096
#define MS_MOVE		8192
#define MS_REC		16384
#define MS_PRIVATE	262144
#define MS_SLAVE	524288
#define MS_SHARED	1048576

static int str_has(const char *h, const char *n)
{
	int i, j;

	for (i = 0; h[i]; i++) {
		for (j = 0; n[j] && h[i + j] == n[j]; j++)
			;
		if (!n[j])
			return 1;
	}
	return 0;
}

static char *app(char *p, const char *s)
{
	while (*s)
		*p++ = *s++;
	return p;
}

static char *appnum(char *p, int v)
{
	char t[12];
	int n = 0;

	if (v == 0) {
		*p++ = '0';
		return p;
	}
	while (v) {
		t[n++] = '0' + (v % 10);
		v /= 10;
	}
	while (n)
		*p++ = t[--n];
	return p;
}

/* Find a GPT partition by PARTNAME and return its number (0 if absent). */
static int find_part(const char *name)
{
	char path[72], buf[256];
	int i, n;

	for (i = 1; i <= 40; i++) {
		char *p = path;

		p = app(p, "/sys/class/block/mmcblk0p");
		p = appnum(p, i);
		p = app(p, "/uevent");
		*p = 0;
		n = read_str(path, buf, sizeof(buf) - 1);
		if (n <= 0)
			continue;
		buf[n] = 0;
		if (str_has(buf, "PARTNAME=") && str_has(buf, name))
			return i;
	}
	return 0;
}

static int part_path(int part, char *out)
{
	char *p = out;

	p = app(p, "/dev/mmcblk0p");
	p = appnum(p, part);
	*p = 0;
	return 0;
}

static int write_file(const char *path, const char *s)
{
	long fd, r;
	int len = 0;

	while (s[len])
		len++;
	fd = sc4(SYS_openat, AT_FDCWD, (long)path,
		 O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return -1;
	r = sc3(SYS_write, fd, (long)s, len);
	sc1(SYS_close, fd);
	return r == len ? 0 : -1;
}

/* A zero-filled ramdisk file large enough for a bootloader_message. */
static int create_zero_file(const char *path, int len)
{
	static char zero[2048];
	long fd, r;

	fd = sc4(SYS_openat, AT_FDCWD, (long)path,
		 O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0)
		return -1;
	r = sc3(SYS_write, fd, (long)zero, len);
	sc1(SYS_close, fd);
	return r == len ? 0 : -1;
}

static void dev_link(const char *tgt, const char *lnk)
{
	sc3(SYS_symlinkat, (long)tgt, AT_FDCWD, (long)lnk);
}

/* ueventd runs only after handoff; apexd-bootstrap uses /dev/block/loop%d
 * immediately, so provide the standard block namespace ourselves. */
static void dev_links(void)
{
	static const struct { const char *n; int p; } pt[] = {
		{"recovery", 1}, {"para", 2}, {"expdb", 3}, {"nvcfg", 4},
		{"nvdata", 5}, {"metadata", 6}, {"protect1", 7}, {"protect2", 8},
		{"seccfg", 9}, {"oemkeystore", 10}, {"proinfo", 11},
		{"md1img", 12}, {"md1dsp", 13}, {"md1arm7", 14}, {"md3img", 15},
		{"scp1", 16}, {"scp2", 17}, {"nvram", 18}, {"lk", 19},
		{"lk2", 20}, {"boot", 21}, {"logo", 22}, {"tee1", 23},
		{"tee2", 24}, {"keystore", 25}, {"cust", 26}, {"system", 27},
		{"cache", 28}, {"userdata", 29}, {"otp", 30}, {"flashinfo", 31},
	};
	char t[40], l[80];
	char *q;
	int i;

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/block", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/block/by-name", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/block/mapper", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/block/mapper/by-uuid", 0755);
	dev_link("/dev/loop-control", "/dev/block/loop-control");
	for (i = 0; i < 8; i++) {
		q = app(t, "/dev/loop"); q = appnum(q, i); *q = 0;
		q = app(l, "/dev/block/loop"); q = appnum(q, i); *q = 0;
		if (have(t))
			dev_link(t, l);
	}
	if (have("/dev/mmcblk0"))
		dev_link("/dev/mmcblk0", "/dev/block/mmcblk0");
	for (i = 0; i < 2; i++) {
		q = app(t, "/dev/mmcblk0boot"); q = appnum(q, i); *q = 0;
		q = app(l, "/dev/block/mmcblk0boot"); q = appnum(q, i); *q = 0;
		if (have(t))
			dev_link(t, l);
	}
	if (have("/dev/mmcblk0rpmb"))
		dev_link("/dev/mmcblk0rpmb", "/dev/block/mmcblk0rpmb");
	for (i = 1; i <= 40; i++) {
		q = app(t, "/dev/mmcblk0p"); q = appnum(q, i); *q = 0;
		q = app(l, "/dev/block/mmcblk0p"); q = appnum(q, i); *q = 0;
		if (have(t))
			dev_link(t, l);
	}
	for (i = 0; i < (int)(sizeof(pt) / sizeof(pt[0])); i++) {
		q = app(t, "/dev/mmcblk0p"); q = appnum(q, pt[i].p); *q = 0;
		q = app(l, "/dev/block/by-name/"); q = app(q, pt[i].n); *q = 0;
		if (have(t))
			dev_link(t, l);
	}
	klog_hex("nikel-dev: /dev/block/loop0=", have("/dev/block/loop0"));
	klog_hex("nikel-dev: /dev/device-mapper=", have("/dev/device-mapper"));
	klog_hex("nikel-dev: by-name/system=", have("/dev/block/by-name/system"));
	klog_hex("nikel-dev: by-name/userdata=", have("/dev/block/by-name/userdata"));
}

/* Android's first stage/ueventd normally provides /dev/device-mapper
 * (DM control, char 10:236).  apexd-bootstrap needs it before ueventd has
 * finished, so create the node and the usual symlink ourselves. */
static void dev_dm(void)
{
	const unsigned int dm_ctrl = (10 << 8) | 236;

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/mapper", 0755);
	sc4(SYS_mknodat, AT_FDCWD, (long)"/dev/mapper/control",
	    0020000 | 0600, dm_ctrl);
	sc3(SYS_symlinkat, (long)"/dev/mapper/control", AT_FDCWD,
	    (long)"/dev/device-mapper");
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/dm-user", 0755);
	klog_hex("nikel-dev: dm control=", have("/dev/mapper/control"));
	klog_hex("nikel-dev: device-mapper=", have("/dev/device-mapper"));
}

/* Keep the ACM console alive after PID 1 becomes the GSI init. */
/* The /dev/kmsg fd stops delivering records after the switch-root for reasons
 * that are still unclear.  SYSLOG_ACTION_READ_ALL (3) returns the whole kernel
 * ring buffer without consuming it, so keep the latest complete log at a fixed
 * p28 offset (16 MiB); TWRP can then dd it out even if console-ramoops filled.
 */
#define NIKEL_FULLLOG_OFF (16UL * 1024 * 1024)
static char nikel_full_log[1 << 20];

static void cache_dump_full(void)
{
	long n;

	if (cache_fd < 0)
		return;
	n = sc3(SYS_syslog, 3, (long)nikel_full_log,
		(long)sizeof(nikel_full_log) - 1);
	if (n <= 0)
		return;
	if (sc4(SYS_pwrite64, cache_fd, (long)nikel_full_log, n,
		(long)NIKEL_FULLLOG_OFF) == n)
		sc1(SYS_fsync, cache_fd);
}

static void console_handoff(void)
{
	long pid;
	static char buf[8192];
	int i, n;

	pid = sc5(SYS_clone, 17 /*SIGCHLD*/, 0, 0, 0, 0);
	klog_hex("nikel-gsi: console child pid=", (unsigned int)pid);
	if (pid > 0) {
		console_child = 1;
		console_pid = pid;
		return;
	}
	if (pid < 0)
		return;

	if (kmsg_fd >= 0) {
		sc1(SYS_close, kmsg_fd);
		kmsg_fd = -1;
	}
	kmsg_fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg",
		      O_RDONLY | O_NONBLOCK, 0);
	/* Keep a raw copy on p28 so a later TWRP boot cannot erase the log
	 * before it is read.  p28 is not used as a filesystem on this GSI. */
	cache_open_append();
	for (i = 0;; i++) {
		int drained = 0;
		/* Drain the whole backlog each pass; otherwise the 1 s
		 * pacing leaves /cache far behind and a quick failure loses
		 * its early log. */
		while ((n = kmsg_pull(buf, sizeof(buf) - 512)) > 0) {
			ring_add(buf, n);
			/* p28 is the reliable channel: write it before any
			 * USB work so a wedged ACM endpoint cannot stall the
			 * log. */
			if (cache_fd >= 0)
				cache_append(buf, n);
			drained = 1;
		}
		if (drained) {
			if ((i % 3) == 0)
				gser_service(buf, 0);
		} else if ((i % 3) == 0) {
			gser_service(0, 0);
		}
		if ((i % 15) == 0)
			cache_dump_full();
		/* heartbeat so a later reader can see whether this child is
		 * still alive (and whether init killed it) */
		if ((i % 5) == 0) {
			char hb[64];
			char *q = app(hb, "nikel-console: alive ");
			char *e;

			q = appnum(q, i);
			*q++ = '\n';
			e = q;
			if (cache_fd >= 0)
				cache_append(hb, (int)(e - hb));
		}
		/* tail replay every 15 s for a late host */
		if ((i % 15) == 0)
			gser_replay();
		/* paced snapshot well after the p27 mount has completed */
		if (i == 20)
			proc_dump();
		sleep_ms(1000);
	}
}

/* Android wants to create its own configfs g1 for adbd.  Stop our ACM
 * gadget (and its console child) before handing over the UDC. */
static void gadget_teardown(void)
{
	/* Minimal handoff: only free the UDC.  Keep g1, the ACM function and
	 * the console child so Android can add ffs.adb to the existing gadget
	 * and adbd can coexist with the console. */
	write_file("/sys/kernel/config/usb_gadget/g1/UDC", "");
	sleep_ms(150);
	klog("nikel-gsi: unbound UDC (g1 kept for Android)\n");
}

static const char *part_fstype(int part)
{
	char dev[64];
	unsigned char m[4];
	long fd, r;

	part_path(part, dev);
	fd = sc4(SYS_openat, AT_FDCWD, (long)dev, O_RDONLY, 0);
	if (fd < 0)
		return 0;

	r = sc4(SYS_pread64, fd, (long)m, 4, 0x438);
	if (r == 4 && m[0] == 0x53 && m[1] == 0xef) {
		sc1(SYS_close, fd);
		return "ext4";
	}
	r = sc4(SYS_pread64, fd, (long)m, 4, 0x400);
	if (r == 4 && m[0] == 0x10 && m[1] == 0x20 &&
	    m[2] == 0xf5 && m[3] == 0xf2) {
		sc1(SYS_close, fd);
		return "f2fs";
	}
	sc1(SYS_close, fd);
	return 0;
}



/* surfaceflinger.rc: drop the onrestart that restarts zygote.  Without a
 * vendor GPU the render engine aborts; letting that kill zygote prevents
 * system_server from ever starting, so keep zygote alive for the headless
 * bring-up. */
static void filter_sf_rc(void)
{
	static char in[4096], out[4096];
	int n, i, start = 0, o = 0;

	n = read_str("/system_raw/system/etc/init/surfaceflinger.rc", in,
		     sizeof(in) - 1);
	if (n <= 0) {
		klog("nikel-gsi: surfaceflinger.rc read failed\n");
		return;
	}
	in[n] = 0;
	for (i = 0; i <= n; i++) {
		char *line;
		int l, j;

		if (i < n && in[i] != '\n')
			continue;
		if (i < n)
			in[i] = 0;
		line = in + start;
		if (str_has(line, "onrestart")) {
			start = i + 1;
			continue;
		}
		l = 0;
		while (line[l]) l++;
		if (o + l + 8 < (int)sizeof(out)) {
			for (j = 0; j < l; j++) out[o++] = line[j];
			out[o++] = '\n';
		}
		start = i + 1;
	}
	out[o] = 0;
	write_file("/system_root/system/etc/init/surfaceflinger.rc", out);
	klog_hex("nikel-gsi: surfaceflinger rc bytes=", (unsigned int)o);
}

/* Copy an rc file from the raw GSI into the volatile overlay, stripping
 * reboot_on_failure so a missing kernel feature cannot reboot the device.
 * Adds stdio_to_kmsg to each service so failures remain visible. */
static void filter_no_reboot_rc(const char *name)
{
	static char in[8192], out[8192];
	char rpath[96], wpath[96];
	char *p;
	const char *a = "/system_raw/system/etc/init/";
	const char *b = "/system_root/system/etc/init/";
	int n, i, start = 0, o = 0;

	p = rpath;
	while (*a) *p++ = *a++;
	while (*name) *p++ = *name++;
	*p = 0;
	p = wpath;
	while (*b) *p++ = *b++;
	while (*name) *p++ = *name++;
	*p = 0;

	n = read_str(rpath, in, sizeof(in) - 1);
	if (n <= 0) {
		klog("nikel-gsi: rc read failed\n");
		return;
	}
	in[n] = 0;
	for (i = 0; i <= n; i++) {
		char *line;
		int l, j;

		if (i < n && in[i] != '\n')
			continue;
		if (i < n)
			in[i] = 0;
		line = in + start;
		if (str_has(line, "reboot_on_failure")) {
			start = i + 1;
			continue;
		}
		l = 0;
		while (line[l]) l++;
		if (o + l + 64 < (int)sizeof(out)) {
			for (j = 0; j < l; j++) out[o++] = line[j];
			out[o++] = '\n';
			if (str_has(line, "service ")) {
				const char *m = "    stdio_to_kmsg\n";
				while (*m) out[o++] = *m++;
			}
		}
		start = i + 1;
	}
	out[o] = 0;
	write_file(wpath, out);
	klog_hex(name, (unsigned int)o);
}

/* Rewrite /system/etc/init/apexd.rc in the volatile overlay: drop the
 * apexd-bootstrap reboot_on_failure and add stdio_to_kmsg.  The GSI image is
 * untouched; init reads the merged overlay copy. */
static void filter_apexd_rc(void)
{
	static char in[8192], out[8192];
	int n, i, start = 0, o = 0;
	char *line;

	n = read_str("/system_raw/system/etc/init/apexd.rc", in, sizeof(in) - 1);
	if (n <= 0) {
		klog("nikel-gsi: apexd.rc read failed\n");
		return;
	}
	in[n] = 0;
	for (i = 0; i <= n; i++) {
		if (i < n && in[i] != '\n')
			continue;
		if (i < n)
			in[i] = 0;
		line = in + start;
		if (!str_has(line, "reboot_on_failure")) {
			int l = 0, j;
			while (line[l])
				l++;
			if (o + l + 32 < (int)sizeof(out)) {
				for (j = 0; j < l; j++)
					out[o++] = line[j];
				out[o++] = '\n';
				if (str_has(line, "service apexd")) {
					const char *s = "    stdio_to_kmsg\n";
					while (*s)
						out[o++] = *s++;
				}
			}
		}
		start = i + 1;
	}
	out[o] = 0;
	write_file("/system_root/system/etc/init/apexd.rc", out);
	klog_hex("nikel-gsi: apexd rc bytes=", (unsigned int)o);
}

/* Keep vold's first failure visible in kmsg instead of immediately rebooting
 * with vold-fail.  The GSI image is unchanged; this is an overlay copy. */
static void filter_vold_rc(void)
{
	static char in[4096], out[4096];
	int n, i, start = 0, o = 0, in_vold = 0, stdio_added = 0;
	char *line;

	n = read_str("/system_raw/system/etc/init/vold.rc", in, sizeof(in) - 1);
	if (n <= 0) {
		klog("nikel-gsi: vold.rc read failed\n");
		return;
	}
	in[n] = 0;
	for (i = 0; i <= n; i++) {
		int l, j;
		if (i < n && in[i] != '\n')
			continue;
		if (i < n)
			in[i] = 0;
		line = in + start;
		if (str_has(line, "service vold "))
			in_vold = 1;
		else if (in_vold && str_has(line, "service "))
			in_vold = 0;
		if (in_vold && str_has(line, "reboot_on_failure")) {
			start = i + 1;
			continue;
		}
		/* vold's executable command spans backslash-continued lines; put
		 * the service option after the command, immediately before class. */
		if (in_vold && !stdio_added && str_has(line, "class core")) {
			const char *m = "    stdio_to_kmsg\n";
			while (*m && o < (int)sizeof(out) - 2) out[o++] = *m++;
			stdio_added = 1;
		}
		l = 0;
		while (line[l]) l++;
		if (o + l + 2 < (int)sizeof(out)) {
			for (j = 0; j < l; j++) out[o++] = line[j];
			out[o++] = '\n';
		}
		start = i + 1;
	}
	out[o] = 0;
	write_file("/system_root/system/etc/init/vold.rc", out);
	klog_hex("nikel-gsi: vold rc bytes=", (unsigned int)o);
	klog_hex("nikel-gsi: vold stdio inserted=", stdio_added);
}

/* Probe the mount operations used by Android SecondStageMain in a child
 * private mount namespace.  This is diagnostic only; the child exits before
 * the real init handoff and cannot alter the parent's mounts. */
static void namespace_probe(void)
{
	long pid, r, bootstrap_fd, default_fd;
	unsigned long ns = 0x00020000; /* CLONE_NEWNS */

	pid = sc5(SYS_clone, 17 /*SIGCHLD*/, 0, 0, 0, 0);
	klog_hex("nikel-ns: probe pid=", (unsigned int)pid);
	if (pid != 0)
		return;

	r = sc1(SYS_unshare, ns);
	klog_hex("nikel-ns: unshare rc=", (unsigned int)r);
	if (r < 0)
		goto done;
	/* unshare inherits shared peer groups; privatize first so diagnostic
	 * mounts cannot propagate into PID 1's namespace. */
	r = sc5(SYS_mount, 0, (long)"/", 0, MS_PRIVATE | MS_REC, 0);
	klog_hex("nikel-ns: root private rc=", (unsigned int)r);
	if (r < 0)
		goto done;
	r = sc1(SYS_chroot, (long)"/system_root");
	klog_hex("nikel-ns: chroot rc=", (unsigned int)r);
	if (r < 0)
		goto done;
	sc1(SYS_chdir, (long)"/");

	r = sc5(SYS_mount, 0, (long)"/", 0, MS_SHARED | MS_REC, 0);
	klog_hex("nikel-ns: root shared rc=", (unsigned int)r);
	bootstrap_fd = sc4(SYS_openat, AT_FDCWD, (long)"/proc/self/ns/mnt", O_RDONLY, 0);
	klog_hex("nikel-ns: bootstrap ns fd=", (unsigned int)bootstrap_fd);
	r = sc5(SYS_mount, (long)"tmpfs", (long)"/apex", (long)"tmpfs",
		MS_NOEXEC | MS_NOSUID | MS_NODEV, (long)"mode=0755,uid=0,gid=0");
	klog_hex("nikel-ns: apex tmpfs rc=", (unsigned int)r);
	r = sc5(SYS_mount, (long)"tmpfs", (long)"/bootstrap-apex", (long)"tmpfs",
		MS_NOEXEC | MS_NOSUID | MS_NODEV, (long)"mode=0755,uid=0,gid=0");
	klog_hex("nikel-ns: bootstrap tmpfs rc=", (unsigned int)r);
	r = sc5(SYS_mount, (long)"tmpfs", (long)"/linkerconfig", (long)"tmpfs",
		MS_NOEXEC | MS_NOSUID | MS_NODEV, (long)"mode=0755,uid=0,gid=0");
	klog_hex("nikel-ns: linkerconfig tmpfs rc=", (unsigned int)r);
	r = sc5(SYS_mount, 0, (long)"/apex", 0, MS_PRIVATE, 0);
	klog_hex("nikel-ns: apex private rc=", (unsigned int)r);
	r = sc5(SYS_mount, 0, (long)"/linkerconfig", 0, MS_PRIVATE, 0);
	klog_hex("nikel-ns: linkerconfig private rc=", (unsigned int)r);

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/mnt/user", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/mnt/installer", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/mnt/androidwritable", 0755);
	r = sc5(SYS_mount, (long)"/mnt/user", (long)"/mnt/installer", 0, MS_BIND | MS_REC, 0);
	klog_hex("nikel-ns: bind installer rc=", (unsigned int)r);
	r = sc5(SYS_mount, (long)"/mnt/user", (long)"/mnt/androidwritable", 0, MS_BIND | MS_REC, 0);
	klog_hex("nikel-ns: bind writable rc=", (unsigned int)r);
	r = sc5(SYS_mount, 0, (long)"/mnt/installer", 0, MS_SLAVE, 0);
	klog_hex("nikel-ns: installer slave rc=", (unsigned int)r);
	r = sc5(SYS_mount, 0, (long)"/mnt/androidwritable", 0, MS_SLAVE, 0);
	klog_hex("nikel-ns: writable slave rc=", (unsigned int)r);
	r = sc5(SYS_mount, 0, (long)"/mnt/installer", 0, MS_SHARED, 0);
	klog_hex("nikel-ns: installer shared rc=", (unsigned int)r);
	r = sc5(SYS_mount, 0, (long)"/mnt/androidwritable", 0, MS_SHARED, 0);
	klog_hex("nikel-ns: writable shared rc=", (unsigned int)r);
	r = sc1(SYS_unshare, ns);
	klog_hex("nikel-ns: second unshare rc=", (unsigned int)r);
	default_fd = sc4(SYS_openat, AT_FDCWD, (long)"/proc/self/ns/mnt", O_RDONLY, 0);
	klog_hex("nikel-ns: default ns fd=", (unsigned int)default_fd);
	r = sc3(SYS_setns, bootstrap_fd, ns, 0);
	klog_hex("nikel-ns: setns bootstrap rc=", (unsigned int)r);
	r = sc5(SYS_mount, (long)"/bootstrap-apex", (long)"/apex", 0, MS_BIND | MS_REC, 0);
	klog_hex("nikel-ns: bind bootstrap apex rc=", (unsigned int)r);
	if (default_fd >= 0) sc1(SYS_close, default_fd);
	if (bootstrap_fd >= 0) sc1(SYS_close, bootstrap_fd);

done:
	sc1(SYS_exit, 0);
}

/* Temporarily skip the early apexd bootstrap triggers in the overlay init.rc.
 * This isolates whether that exec_start is the reboot source; the GSI image
 * remains unchanged. */
static void filter_init_rc(void)
{
	static char in[65536], out[65536];
	int n, i, start = 0, o = 0, skipped = 0, in_ueventd = 0;

	n = read_str("/system_raw/system/etc/init/hw/init.rc", in, sizeof(in) - 1);
	if (n <= 0) {
		klog("nikel-gsi: init.rc read failed\n");
		return;
	}
	in[n] = 0;
	for (i = 0; i <= n; i++) {
		char *line;
		int l, j;

		if (i < n && in[i] != '\n')
			continue;
		if (i < n)
			in[i] = 0;
		line = in + start;
		if (str_has(line, "service ueventd "))
			in_ueventd = 1;
		else if (str_has(line, "service ") && in_ueventd)
			in_ueventd = 0;
		if (str_has(line, "vdc ")) {
			/* vdc talks to vold, and vold is blocked waiting for
			 * keystore2/android.security.maintenance (no vendor
			 * KeyMint).  exec waits for vdc, which blocked
			 * on-post-fs before "restart apexd". */
			const char *m =
				"    # nikel: vdc skipped (no vendor KeyMint)\n";
			while (*m) out[o++] = *m++;
		} else if (str_has(line, "exec_start apexd-bootstrap")) {
			/* Run the bootstrap activation synchronously: exec_start
			 * only forks it, so perform_apex_config/linkerconfig
			 * raced it and saw an empty /apex.  init's exec waits and
			 * init already has the required capabilities. */
			const char *m =
				"    restorecon_recursive /dev\n"
				"    restorecon_recursive /vendor\n"
				"    write /dev/kmsg NIKEL_APEXD_EXEC\n"
				"    exec -- /system/bin/apexd --bootstrap\n"
				"    write /dev/kmsg NIKEL_APEXD_EXEC_DONE\n";
			while (*m) out[o++] = *m++;
		} else if (in_ueventd && str_has(line, "critical")) {
			/* Keep ueventd failure from forcing a blind bootloader reboot. */
		} else {
			if (str_has(line, "restart apexd")) {
				/* First-stage init creates /data/apex{,/active,
				 * /decompressed,/sessions} and /data/misc/apexdata
				 * before SELinux policy is loaded, so on a fresh or
				 * old userdata those directories are unlabeled.
				 * Enforcing apexd gets EACCES on
				 * /data/apex/sessions and aborts; the system then
				 * blocks on apexd.status=activated.  Relabel the
				 * first-stage directories after policy/file_contexts
				 * load and before apexd starts.  --force bypasses the
				 * restorecon digest check, which otherwise skips the
				 * whole /data/apex tree and misses a newly created
				 * unlabeled subdirectory. */
				const char *m =
					"    restorecon --recursive --force /data/apex\n"
					"    restorecon --recursive --force /data/misc/apexdata\n";
				while (*m && o < (int)sizeof(out) - 2) out[o++] = *m++;
			}
			l = 0;
			while (line[l]) l++;
			if (o + l + 128 < (int)sizeof(out)) {
				for (j = 0; j < l; j++) out[o++] = line[j];
				out[o++] = '\n';
				if (str_has(line, "service ueventd ")) {
					const char *m = "    stdio_to_kmsg\n";
					while (*m) out[o++] = *m++;
				}
				if (str_has(line, "on early-init")) {
					/* /apex is already the tmpfs init mounted;
					 * attach the staged adbd payload here. */
					const char *m =
						"    write /dev/kmsg NIKEL_EARLY_INIT\n"
						/* Stage the adbd payload outside /apex so the
						 * mountpoint does not collide with apexd's
						 * /apex/com.android.adbd@<ver> mount + symlink.
						 * The symlink gives init the early path. */
						"    mkdir /apex-staged 0755\n"
						"    mkdir /apex-staged/com.android.adbd 0755\n"
						"    mount ext4 /dev/block/adbd /apex-staged/com.android.adbd ro\n"
						"    symlink /apex-staged/com.android.adbd /apex/com.android.adbd\n";
					while (*m) out[o++] = *m++;
				} else if (str_has(line, "start ueventd")) {
					const char *m = "    write /dev/kmsg NIKEL_AFTER_UEVENTD_START\n";
					while (*m) out[o++] = *m++;
				} else if (str_has(line, "mount tracefs")) {
					const char *m = "    write /dev/kmsg NIKEL_AFTER_TRACEFS\n";
					while (*m) out[o++] = *m++;
				} else if (str_has(line, "on init")) {
					const char *m = "    write /dev/kmsg NIKEL_ON_INIT\n";
					while (*m) out[o++] = *m++;
				} else if (str_has(line, "on late-init")) {
					const char *m = "    write /dev/kmsg NIKEL_LATE_INIT\n";
					while (*m) out[o++] = *m++;
				} else if (str_has(line, "perform_apex_config --bootstrap")) {
					const char *m = "    write /dev/kmsg NIKEL_APEXD_PERFORM\n";
					while (*m) out[o++] = *m++;
				}
			}
		}
		start = i + 1;
	}
	out[o] = 0;
	{
		const char *fs_action = "\non fs\n    write /dev/kmsg NIKEL_FORCE_FS_MT6797\n    mount_all /fstab.mt6797\n";
		while (*fs_action && o < (int)sizeof(out) - 2)
			out[o++] = *fs_action++;
		out[o] = 0;
	}
	write_file("/system_root/system/etc/init/hw/init.rc", out);
	klog_hex("nikel-gsi: init bootstrap lines skipped=", skipped);
	klog_hex("nikel-gsi: init.rc overlay bytes=", o);
}

/* Probe the fixed GSI ext4 root inode directly before mounting it.
 * For this image, inode #2 is at byte 16640 and i_extra_isize is at +128. */
static void probe_gsi_root_inode(int part)
{
	char dev[64];
	unsigned char b[160];
	long fd, n;
	unsigned int extra;

	part_path(part, dev);
	fd = sc4(SYS_openat, AT_FDCWD, (long)dev, O_RDONLY, 0);
	if (fd < 0) {
		klog_hex("nikel-gsi: raw inode open rc=", (unsigned int)fd);
		return;
	}
	n = sc4(SYS_pread64, fd, (long)b, sizeof(b), 16640);
	sc1(SYS_close, fd);
	klog_hex("nikel-gsi: raw inode pread rc=", (unsigned int)n);
	if (n >= 130) {
		extra = b[128] | ((unsigned int)b[129] << 8);
		klog_hex("nikel-gsi: raw inode extra_isize=", extra);
		klog_hex("nikel-gsi: raw inode mode=", b[0] | ((unsigned int)b[1] << 8));
	}
}

/* ------------------------------------------------------------------ */
/* Filesystem read verification and an out-of-tree apexd bootstrap run. */

static int read_all(const char *path, unsigned char *buf, int max)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);
	int off = 0;

	if (fd < 0)
		return -1;
	while (off < max) {
		long n = sc3(SYS_read, fd, (long)(buf + off), max - off);

		if (n < 0) {
			sc1(SYS_close, fd);
			return -2;
		}
		if (n == 0)
			break;
		off += (int)n;
	}
	sc1(SYS_close, fd);
	return off;
}

static unsigned long long fnv64(const unsigned char *p, int n)
{
	unsigned long long h = 0xcbf29ce484222325ULL;
	int i;

	for (i = 0; i < n; i++) {
		h ^= p[i];
		h *= 0x100000001b3ULL;
	}
	return h;
}

static void klog_hex64(const char *pfx, unsigned long long v)
{
	static const char hx[] = "0123456789abcdef";
	char b[128];
	int i = 0, sh;
	long fd;

	while (*pfx && i < 100)
		b[i++] = *pfx++;
	b[i++] = '0';
	b[i++] = 'x';
	for (sh = 60; sh >= 0; sh -= 4)
		b[i++] = hx[(v >> sh) & 0xf];
	b[i++] = '\n';
	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY, 0);
	if (fd >= 0) {
		sc3(SYS_write, fd, (long)b, i);
		sc1(SYS_close, fd);
	}
}

static void klog_bytes(const char *pfx, const unsigned char *p, int n)
{
	static const char hx[] = "0123456789abcdef";
	char b[160];
	int i = 0, j;
	long fd;

	while (*pfx && i < 100)
		b[i++] = *pfx++;
	for (j = 0; j < n && i < 150; j++) {
		b[i++] = hx[(p[j] >> 4) & 0xf];
		b[i++] = hx[p[j] & 0xf];
	}
	b[i++] = '\n';
	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY, 0);
	if (fd >= 0) {
		sc3(SYS_write, fd, (long)b, i);
		sc1(SYS_close, fd);
	}
}

/* Read one file repeatedly and compare with a host-computed FNV-1a hash.
 * All filesystem reads are currently served by the MT6797 FIFO/PIO path, so
 * a silent mismatch here would explain corrupted init/property data. */
static void file_read_test(const char *tag, const char *path,
			   unsigned long long expect, int runs)
{
	static unsigned char base[140000];
	static unsigned char cur[140000];
	int len, i, bad = 0, badrun = -1, badoff = -1, badlen = 0, badnull = 0;
	unsigned long long h;

	len = read_all(path, base, sizeof(base));
	if (len <= 0) {
		klogs("nikel-test: ", tag);
		klog_hex("  read rc=", (unsigned int)len);
		return;
	}
	h = fnv64(base, len);
	for (i = 0; i < runs; i++) {
		int l2 = read_all(path, cur, sizeof(cur));
		int j;

		if (l2 != len || fnv64(cur, l2 > 0 ? l2 : 0) != h) {
			bad++;
			if (badrun < 0) {
				badrun = i;
				badlen = l2;
				badnull = (l2 <= 0);
				badoff = 0;
				while (badoff < len && badoff < (l2 > 0 ? l2 : 0) &&
				       cur[badoff] == base[badoff])
					badoff++;
			}
		}
	}
	klogs("nikel-test: ", tag);
	klog_hex("  len=", (unsigned int)len);
	klog_hex64("  fnv=", h);
	klog_hex64("  expect=", expect);
	klog_hex("  runs=", (unsigned int)runs);
	klog_hex("  bad=", (unsigned int)bad);
	if (badrun >= 0) {
		klog_hex("  badrun=", (unsigned int)badrun);
		klog_hex("  badlen=", (unsigned int)badlen);
		klog_hex("  badnull=", (unsigned int)badnull);
		klog_hex("  badoff=", (unsigned int)badoff);
		klog_bytes("  good=", base + (badoff > 8 ? badoff - 8 : 0), 16);
		if (!badnull)
			klog_bytes("  bad =", cur + (badoff > 8 ? badoff - 8 : 0), 16);
	}
}

/* Streaming hash over a large file, with the page cache dropped between
 * runs so every pass really reads the MMC.  Small files stay cached and
 * therefore cannot expose a FIFO/CRC problem. */
static unsigned long long file_stream_fnv(const char *path, int *lenp, int *rcp)
{
	static unsigned char buf[65536];
	unsigned long long h = 0xcbf29ce484222325ULL;
	long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);
	int total = 0;

	if (fd < 0) {
		*lenp = 0;
		*rcp = (int)fd;
		return 0;
	}
	for (;;) {
		long n = sc3(SYS_read, fd, (long)buf, sizeof(buf));
		int i;

		if (n < 0) {
			*rcp = (int)n;
			break;
		}
		if (n == 0) {
			*rcp = 0;
			break;
		}
		total += (int)n;
		for (i = 0; i < (int)n; i++) {
			h ^= buf[i];
			h *= 0x100000001b3ULL;
		}
	}
	sc1(SYS_close, fd);
	*lenp = total;
	return h;
}

static void file_stream_test(const char *tag, const char *path,
			     unsigned long long expect, int runs)
{
	unsigned long long h0 = 0;
	int i, len = 0, rc = 0, bad = 0, badrun = -1, badlen = 0, badrc = 0;

	for (i = 0; i < runs; i++) {
		int l = 0, r = 0;
		unsigned long long h;

		write_file("/proc/sys/vm/drop_caches", "1");
		h = file_stream_fnv(path, &l, &r);
		if (i == 0) {
			h0 = h;
			len = l;
			rc = r;
		}
		if (r != 0 || l != len || h != h0) {
			bad++;
			if (badrun < 0) {
				badrun = i;
				badlen = l;
				badrc = r;
			}
		}
	}
	klogs("nikel-test: ", tag);
	klog_hex("  len=", (unsigned int)len);
	klog_hex64("  fnv=", h0);
	klog_hex64("  expect=", expect);
	klog_hex("  runs=", (unsigned int)runs);
	klog_hex("  bad=", (unsigned int)bad);
	klog_hex("  rc=", (unsigned int)rc);
	if (badrun >= 0) {
		klog_hex("  badrun=", (unsigned int)badrun);
		klog_hex("  badlen=", (unsigned int)badlen);
		klog_hex("  badrc=", (unsigned int)badrc);
	}
}

static void gsi_read_selftest(void)
{
	file_read_test("raw-system_ext_props",
		"/system_raw/system/system_ext/etc/selinux/system_ext_property_contexts",
		0xc344e1f9b07c0325ULL, 40);
	file_read_test("ovl-system_ext_props",
		"/system_root/system/system_ext/etc/selinux/system_ext_property_contexts",
		0xc344e1f9b07c0325ULL, 40);
	file_read_test("raw-product_props",
		"/system_raw/system/product/etc/selinux/product_property_contexts",
		0xdd687f6b884435dbULL, 40);
	file_read_test("ovl-product_props",
		"/system_root/system/product/etc/selinux/product_property_contexts",
		0xdd687f6b884435dbULL, 40);
	file_read_test("raw-system_ext_sepolicy",
		"/system_raw/system/system_ext/etc/selinux/system_ext_sepolicy.cil",
		0x478274cb2b01c8a5ULL, 5);
	file_read_test("ovl-plat_file_contexts",
		"/system_root/system/etc/selinux/plat_file_contexts",
		0xb1f439feb41ce3e0ULL, 5);
	file_stream_test("ovl-init",
		"/system_root/system/bin/init",
		0xe1b97c1011cc83daULL, 4);
	file_stream_test("ovl-bootstrap-linker",
		"/system_root/system/bin/bootstrap/linker64",
		0x75c184beb9f1421aULL, 4);
	file_stream_test("ovl-apexd",
		"/system_root/system/bin/apexd",
		0xc55509fba15dad70ULL, 2);
}

#ifndef O_DIRECTORY
#define O_DIRECTORY     040000	/* arch/arm64/include/uapi/asm/fcntl.h */
#endif
#ifndef O_DIRECT
#define O_DIRECT        0200000	/* arch/arm64/include/uapi/asm/fcntl.h */
#endif

static int dir_count(const char *path)
{
	char buf[1024];
	long fd = sc4(SYS_openat, AT_FDCWD, (long)path,
		      O_RDONLY | O_DIRECTORY, 0);
	int n, total = 0;

	if (fd < 0)
		return -1;
	while ((n = (int)sc3(SYS_getdents64, fd, (long)buf, sizeof(buf))) > 0) {
		int off = 0;

		while (off + 19 <= n) {
			unsigned short reclen =
				*(unsigned short *)(buf + off + 16);
			const char *name = buf + off + 19;

			if (reclen < 19 || off + reclen > n)
				break;
			if (!(name[0] == '.' &&
			      (name[1] == 0 ||
			       (name[1] == '.' && name[2] == 0))))
				total++;
			off += reclen;
		}
	}
	sc1(SYS_close, fd);
	return total;
}

#define LOOP_SET_FD        0x4C00
#define LOOP_CLR_FD        0x4C01
#define LOOP_SET_STATUS64  0x4C04
#define LOOP_CTL_GET_FREE  0x4C82
#define LO_FLAGS_READ_ONLY 1

struct loop_info64 {
	unsigned long long lo_device;
	unsigned long long lo_inode;
	unsigned long long lo_rdevice;
	unsigned long long lo_offset;
	unsigned long long lo_sizelimit;
	unsigned int lo_number;
	unsigned int lo_encrypt_type;
	unsigned int lo_encrypt_key_size;
	unsigned int lo_flags;
	unsigned char lo_file_name[64];
	unsigned char lo_crypt_name[64];
	unsigned char lo_encrypt_key[32];
	unsigned long long lo_init[2];
};

/* apexd mounts each APEX payload through a loop device with lo_offset=4096.
 * Reproduce that exactly on the runtime APEX and check the ext4 superblock
 * magic read back through the loop. */
static void loop_selftest(void)
{
	static const char *path =
		"/system_raw/system/apex/com.android.runtime.apex";
	static unsigned char hdr[4096];
	int n, lctl, lfd, ffd, idx;
	long r;
	unsigned int nlen, elen;
	unsigned long long off, size;
	struct loop_info64 info;
	char dev[32];
	char *q;

	ffd = (int)sc4(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);
	if (ffd < 0) {
		klog_hex("nikel-loop: open apex rc=", (unsigned int)ffd);
		return;
	}
	n = (int)sc3(SYS_read, ffd, (long)hdr, sizeof(hdr));
	if (n < 64 || hdr[0] != 'P' || hdr[1] != 'K' || hdr[2] != 3 ||
	    hdr[3] != 4) {
		klog_hex("nikel-loop: local hdr rc=", (unsigned int)n);
		sc1(SYS_close, ffd);
		return;
	}
	{
		unsigned int method = hdr[8] | (hdr[9] << 8);
		unsigned int csize = hdr[18] | (hdr[19] << 8) |
				     (hdr[20] << 16) | (hdr[21] << 24);
		unsigned int usize = hdr[22] | (hdr[23] << 8) |
				     (hdr[24] << 16) | (hdr[25] << 24);

		nlen = hdr[26] | (hdr[27] << 8);
		elen = hdr[28] | (hdr[29] << 8);
		off = 30 + nlen + elen;
		size = usize;
		klog_hex("nikel-loop: method=", method);
		klog_hex("nikel-loop: csize=", csize);
		klog_hex("nikel-loop: usize=", usize);
		klog_hex("nikel-loop: dataoff=", (unsigned int)off);
		klog_hex("nikel-loop: name=", (unsigned int)hdr[30]);
	}

	lctl = (int)sc4(SYS_openat, AT_FDCWD, (long)"/dev/loop-control",
			O_RDWR, 0);
	if (lctl < 0) {
		klog_hex("nikel-loop: loopctl rc=", (unsigned int)lctl);
		sc1(SYS_close, ffd);
		return;
	}
	idx = (int)sc3(SYS_ioctl, lctl, LOOP_CTL_GET_FREE, 0);
	sc1(SYS_close, lctl);
	klog_hex("nikel-loop: free idx=", (unsigned int)idx);
	if (idx < 0) {
		sc1(SYS_close, ffd);
		return;
	}
	q = app(dev, "/dev/loop"); q = appnum(q, idx); *q = 0;
	lfd = (int)sc4(SYS_openat, AT_FDCWD, (long)dev, O_RDWR, 0);
	if (lfd < 0) {
		klog_hex("nikel-loop: open loop rc=", (unsigned int)lfd);
		sc1(SYS_close, ffd);
		return;
	}
	r = sc3(SYS_ioctl, lfd, LOOP_SET_FD, ffd);
	klog_hex("nikel-loop: set_fd rc=", (unsigned int)r);
	{
		unsigned int i;

		for (i = 0; i < sizeof(info); i++)
			((unsigned char *)&info)[i] = 0;
	}
	info.lo_offset = off;
	info.lo_sizelimit = size;
	info.lo_flags = LO_FLAGS_READ_ONLY;
	r = sc3(SYS_ioctl, lfd, LOOP_SET_STATUS64, (long)&info);
	klog_hex("nikel-loop: set_status rc=", (unsigned int)r);
	sc1(SYS_close, lfd);
	sc1(SYS_close, ffd);

	{
		long bfd = sc4(SYS_openat, AT_FDCWD, (long)dev, O_RDONLY, 0);
		unsigned char sb[2048];
		long got = -1;

		if (bfd >= 0) {
			got = sc4(SYS_pread64, bfd, (long)sb, sizeof(sb), 0);
			sc1(SYS_close, bfd);
		}
		klog_hex("nikel-loop: pread rc=", (unsigned int)got);
		if (got > 1100) {
			klog_hex("nikel-loop: ext4 magic=",
				 sb[1080] | (sb[1081] << 8));
			klog_bytes("nikel-loop: sb0=", sb, 16);
		}
	}
	{
		long cf = sc4(SYS_openat, AT_FDCWD, (long)dev, O_RDWR, 0);

		if (cf >= 0) {
			sc3(SYS_ioctl, cf, LOOP_CLR_FD, 0);
			sc1(SYS_close, cf);
		}
	}
}

/* Bypass the page cache (O_DIRECT) and read the same 4 KiB block twice,
 * with an unrelated read in between.  A mismatch proves the block device
 * itself returns unstable data for one LBA; identical data points at the
 * filesystem/cache layer instead. */
static void block_read_test(void)
{
	static unsigned char a[4096] __attribute__((aligned(4096)));
	static unsigned char b[4096] __attribute__((aligned(4096)));
	static unsigned char c[4096] __attribute__((aligned(4096)));
	int fd, i, bad = 0, badzero = 0, firstbad = -1, firstoff = 0;
	int matchc = 0;
	long r;

	fd = (int)sc4(SYS_openat, AT_FDCWD,
		      (long)"/dev/block/mmcblk0p27",
		      O_RDONLY | O_DIRECT, 0);
	klog_hex("nikel-blktest: open rc=", (unsigned int)fd);
	if (fd < 0)
		return;
	for (i = 0; i < 400; i++) {
		unsigned long long off =
			((unsigned long long)(((unsigned int)i * 2654435761u) &
					      0x0fffu)) * 4096ULL;
		int j, d = -1, z = 0, ndiff = 0;

		r = sc4(SYS_pread64, fd, (long)a, 4096, (long)off);
		if (r != 4096)
			continue;
		sc4(SYS_pread64, fd, (long)c, 4096, (long)(off + (1ULL << 20)));
		r = sc4(SYS_pread64, fd, (long)b, 4096, (long)off);
		if (r != 4096)
			continue;
		for (j = 0; j < 4096; j++) {
			if (a[j] != b[j]) {
				if (d < 0)
					d = j;
				ndiff++;
			}
		}
		if (d >= 0) {
			int k, samec = 1;

			for (k = 0; k < 4096; k++) {
				if (b[k] != c[k]) {
					samec = 0;
					break;
				}
			}
			/* The differing region could be the *previous* read's
			 * data; compare sector-sized windows too. */
			bad++;
			{
				int nz = 1;

				for (k = 0; k < 4096; k++) {
					if (a[k] || b[k]) {
						nz = 0;
						break;
					}
				}
				if (nz)
					z = 1;
			}
			if (z)
				badzero++;
			if (samec)
				matchc++;
			if (firstbad < 0) {
				firstbad = i;
				firstoff = (int)off;
				klog_hex("nikel-blktest: diff at=",
					 (unsigned int)off);
				klog_hex("nikel-blktest: diff byte=",
					 (unsigned int)d);
				klog_hex("nikel-blktest: diff count=",
					 (unsigned int)ndiff);
				klog_hex("nikel-blktest: B==C=",
					 (unsigned int)samec);
				klog_bytes("nikel-blktest: A=",
					   a + (d > 8 ? d - 8 : 0), 16);
				klog_bytes("nikel-blktest: B=",
					   b + (d > 8 ? d - 8 : 0), 16);
				klog_bytes("nikel-blktest: C=",
					   c + (d > 8 ? d - 8 : 0), 16);
			}
		}
	}
	klog_hex("nikel-blktest: reads=", 400);
	klog_hex("nikel-blktest: mismatches=", (unsigned int)bad);
	klog_hex("nikel-blktest: zero-mismatch=", (unsigned int)badzero);
	klog_hex("nikel-blktest: B==C cases=", (unsigned int)matchc);
	if (firstbad >= 0) {
		klog_hex("nikel-blktest: firstbad run=", (unsigned int)firstbad);
		klog_hex("nikel-blktest: firstbad off=", (unsigned int)firstoff);
	}
	/* Triple back-to-back reads of the same LBA: no intervening command,
	 * so a mismatch here cannot be cross-request contamination. */
	{
		int tbad = 0, tfirst = -1;

		for (i = 0; i < 120; i++) {
			unsigned long long off =
				((unsigned long long)(((unsigned int)i *
						       2246822519u) & 0x1fffu)) *
				4096ULL;
			int j;

			if (sc4(SYS_pread64, fd, (long)a, 4096, (long)off) != 4096)
				continue;
			if (sc4(SYS_pread64, fd, (long)b, 4096, (long)off) != 4096)
				continue;
			if (sc4(SYS_pread64, fd, (long)c, 4096, (long)off) != 4096)
				continue;
			for (j = 0; j < 4096; j++) {
				if (a[j] != b[j] || b[j] != c[j]) {
					tbad++;
					if (tfirst < 0)
						tfirst = (int)off;
					break;
				}
			}
		}
		klog_hex("nikel-blktest: triple reads=", 120);
		klog_hex("nikel-blktest: triple mismatches=", (unsigned int)tbad);
		if (tfirst >= 0)
			klog_hex("nikel-blktest: triple first off=",
				 (unsigned int)tfirst);
	}
	sc1(SYS_close, fd);
}

/* Mount one pre-installed APEX payload in the current namespace.  Used for the
 * bootstrap set so /system/bin/linker64 exists before init starts lmkd (a
 * critical service) and prng_seeder.  Returns 0 or a negative errno. */
static int apex_mount_one(const char *src, const char *mnt, const char *name)
{
	static unsigned char hdr[4096];
	int ffd, lctl, lfd, idx, n;
	unsigned long long off, size;
	unsigned int method, usize, nlen, elen;
	struct loop_info64 info;
	char dev[32];
	char *q;
	long r;
	int i;

	ffd = (int)sc4(SYS_openat, AT_FDCWD, (long)src, O_RDONLY, 0);
	if (ffd < 0)
		return -1;
	n = (int)sc3(SYS_read, ffd, (long)hdr, sizeof(hdr));
	if (n < 64 || hdr[0] != 'P' || hdr[1] != 'K' || hdr[2] != 3 ||
	    hdr[3] != 4) {
		sc1(SYS_close, ffd);
		return -2;
	}
	method = hdr[8] | (hdr[9] << 8);
	usize = hdr[22] | (hdr[23] << 8) | (hdr[24] << 16) |
		(hdr[25] << 24);
	nlen = hdr[26] | (hdr[27] << 8);
	elen = hdr[28] | (hdr[29] << 8);
	off = 30 + nlen + elen;
	size = usize;
	if (method != 0) {
		sc1(SYS_close, ffd);
		return -3;
	}
	lctl = (int)sc4(SYS_openat, AT_FDCWD, (long)"/dev/loop-control",
			O_RDWR, 0);
	if (lctl < 0) {
		sc1(SYS_close, ffd);
		return -4;
	}
	idx = (int)sc3(SYS_ioctl, lctl, LOOP_CTL_GET_FREE, 0);
	sc1(SYS_close, lctl);
	if (idx < 0) {
		sc1(SYS_close, ffd);
		return -5;
	}
	q = app(dev, "/dev/loop"); q = appnum(q, idx); *q = 0;
	lfd = (int)sc4(SYS_openat, AT_FDCWD, (long)dev, O_RDWR, 0);
	if (lfd < 0) {
		sc1(SYS_close, ffd);
		return -6;
	}
	r = sc3(SYS_ioctl, lfd, LOOP_SET_FD, ffd);
	if (r < 0) {
		sc1(SYS_close, lfd);
		sc1(SYS_close, ffd);
		return -7;
	}
	for (i = 0; i < (int)sizeof(info); i++)
		((unsigned char *)&info)[i] = 0;
	info.lo_offset = off;
	info.lo_sizelimit = size;
	info.lo_flags = LO_FLAGS_READ_ONLY;
	r = sc3(SYS_ioctl, lfd, LOOP_SET_STATUS64, (long)&info);
	sc1(SYS_close, lfd);
	sc1(SYS_close, ffd);
	if (r < 0)
		return -8;

	sc3(SYS_mkdirat, AT_FDCWD, (long)mnt, 0755);
	r = sc5(SYS_mount, (long)dev, (long)mnt, (long)"ext4",
		MS_RDONLY | MS_NOSUID | MS_NODEV, 0);
	klogs("nikel-premount: ", name);
	klog_hex("nikel-premount: mount rc=", (unsigned int)r);
	klog_hex("nikel-premount: loop=", (unsigned int)idx);
	return (int)r;
}

/* srcpfx/mntpfx are absolute paths valid in the caller's namespace.  Called
 * after the switch to the final root so the mounts are children of "/" and
 * are guaranteed to be visible to PID 1 as /apex/<name>. */
static void apex_premount(const char *srcpfx, const char *mntpfx)
{
	static const char *names[] = {
		"com.android.runtime",
		"com.android.i18n",
		"com.android.tzdata",
	};
	char src[128], mnt[96];
	char *q;
	int i;

	sc3(SYS_mkdirat, AT_FDCWD, (long)mntpfx, 0755);
	for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
		q = app(src, srcpfx); q = app(q, names[i]); q = app(q, ".apex");
		*q = 0;
		q = app(mnt, mntpfx); q = app(q, names[i]); *q = 0;
		apex_mount_one(src, mnt, names[i]);
	}
	klog_hex("nikel-premount: have runtime linker=",
		 have("/apex/com.android.runtime/bin/linker64"));
	klog_hex("nikel-premount: have runtime linkerconfig=",
		 have("/apex/com.android.runtime/bin/linkerconfig"));
}

/* Run the stock bootstrap apexd once, in a private mount namespace, with its
 * stdout/stderr sent to kmsg.  This reports exactly why init's
 * exec_start apexd-bootstrap leaves /apex empty without touching the GSI. */
static void apexd_probe(void)
{
	static char *argv[] = { "/system/bin/apexd", "--bootstrap", 0 };
	static char *envp[] = {
		"PATH=/system/bin:/system/xbin",
		"ANDROID_ROOT=/system",
		"ANDROID_DATA=/data",
		0
	};
	int st = 0, i, reaped = 0;
	long pid;

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/linkerconfig", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/linkerconfig/bootstrap",
	    0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/linkerconfig/default",
	    0755);
	write_file("/system_root/linkerconfig/ld.config.txt", "#\n");
	write_file("/system_root/linkerconfig/bootstrap/ld.config.txt", "#\n");
	write_file("/system_root/linkerconfig/default/ld.config.txt", "#\n");
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/dev", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/proc", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/sys", 0755);

	pid = sc5(SYS_clone, SIGCHLD, 0, 0, 0, 0);
	if (pid == 0) {
		long fd, p2, st2 = 0, w;

		sc1(SYS_unshare, CLONE_NEWNS);
		sc5(SYS_mount, 0, (long)"/", 0, MS_REC | MS_PRIVATE, 0);
		sc5(SYS_mount, (long)"/dev", (long)"/system_root/dev", 0,
		    MS_BIND | MS_REC, 0);
		sc5(SYS_mount, (long)"/proc", (long)"/system_root/proc", 0,
		    MS_BIND | MS_REC, 0);
		sc5(SYS_mount, (long)"/sys", (long)"/system_root/sys", 0,
		    MS_BIND | MS_REC, 0);
		klog_hex("nikel-apex: chroot rc=",
			 (unsigned int)sc1(SYS_chroot, (long)"/system_root"));
		sc1(SYS_chdir, (long)"/");
		klog_hex("nikel-apex: have apexd=",
			 have("/system/bin/apexd"));
		klog_hex("nikel-apex: have interp=",
			 have("/system/bin/bootstrap/linker64"));
		{
			unsigned char hdr[4] = { 0, 0, 0, 0 };
			long hf = sc4(SYS_openat, AT_FDCWD,
				      (long)"/system/bin/apexd", O_RDONLY, 0);
			if (hf >= 0) {
				sc3(SYS_read, hf, (long)hdr, 4);
				sc1(SYS_close, hf);
			}
			klog_bytes("nikel-apex: apexd magic=", hdr, 4);
		}

		p2 = sc5(SYS_clone, SIGCHLD, 0, 0, 0, 0);
		if (p2 == 0) {
			fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg",
				 O_WRONLY, 0);
			if (fd >= 0) {
				sc3(SYS_dup3, fd, 1, 0);
				sc3(SYS_dup3, fd, 2, 0);
			}
			{
				long er = sc3(SYS_execve,
					      (long)"/system/bin/apexd",
					      (long)argv, (long)envp);
				const char *m =
					"nikel-apex: execv apexd failed\n";

				sc3(SYS_write, fd >= 0 ? fd : 1, (long)m,
				    slen(m));
				{
					char b[64];
					int k = 0;

					while (*m && k < 30)
						b[k++] = *m++;
					b[k++] = '0';
					b[k++] = 'x';
					{
						static const char hx[] =
							"0123456789abcdef";
						int sh;

						for (sh = 28; sh >= 0; sh -= 4)
							b[k++] = hx[((unsigned int)(-er) >> sh) & 0xf];
					}
					b[k++] = '\n';
					sc3(SYS_write, fd >= 0 ? fd : 1,
					    (long)b, k);
				}
			}
			sc1(SYS_exit, 127);
		}
		for (i = 0; i < 100; i++) {
			w = sc4(SYS_wait4, p2, (long)&st2, 1, 0);
			if (w == p2)
				break;
			sleep_ms(100);
		}
		if (i >= 100) {
			klog("nikel-apex: bootstrap timed out, killing\n");
			sc2(SYS_kill, p2, 9);
			sc4(SYS_wait4, p2, (long)&st2, 0, 0);
			st2 = 0x7f;
		}
		klog_hex("nikel-apex: bootstrap status=", (unsigned int)st2);
		klog_hex("nikel-apex: runtime linker=",
			 have("/apex/com.android.runtime/bin/linker64"));
		klog_hex("nikel-apex: runtime linkerconfig=",
			 have("/apex/com.android.runtime/bin/linkerconfig"));
		klog_hex("nikel-apex: adbd=",
			 have("/apex/com.android.adbd/bin/adbd"));
		klog_hex("nikel-apex: have /apex=", have("/apex"));
		klog_hex("nikel-apex: apex dir count=",
			 (unsigned int)dir_count("/apex"));
		sc1(SYS_exit, 0);
	}
	if (pid < 0) {
		klog_hex("nikel-apex: clone rc=", (unsigned int)pid);
		return;
	}
	for (i = 0; i < 150; i++) {
		long w = sc4(SYS_wait4, pid, (long)&st, 1, 0);

		if (w == pid) {
			reaped = 1;
			break;
		}
		sleep_ms(100);
	}
	if (!reaped) {
		klog("nikel-apex: probe timed out, killing it\n");
		sc2(SYS_kill, pid, 9);
		sc4(SYS_wait4, pid, (long)&st, 0, 0);
	}
	klog_hex("nikel-apex: apexd probe status=", (unsigned int)st);
}

/* Minimal adb path: the adbd payload is staged at /data/nikel/adbd.img (raw
 * ext4, no APEX zip) so it can be mounted with a plain loop device even when
 * the full apexd activation/vold/KeyMint stack is unavailable.  The adbd
 * binary's NEEDED libraries all exist in /system/lib64. */
static void adbd_loop_setup(void)
{
	static const char *img = "/system_root/data/nikel/adbd.img";
	struct loop_info64 info;
	char dev[32];
	int ffd, lctl, lfd, idx, i;
	long r, sz;

	ffd = (int)sc4(SYS_openat, AT_FDCWD, (long)img, O_RDONLY, 0);
	if (ffd < 0) {
		klog_hex("nikel-adbd: no staged image rc=", (unsigned int)ffd);
		return;
	}
	sz = sc3(SYS_lseek, ffd, 0, 2 /* SEEK_END */);
	if (sz <= 0) {
		sc1(SYS_close, ffd);
		klog_hex("nikel-adbd: lseek rc=", (unsigned int)sz);
		return;
	}
	lctl = (int)sc4(SYS_openat, AT_FDCWD, (long)"/dev/loop-control",
			O_RDWR, 0);
	if (lctl < 0) {
		sc1(SYS_close, ffd);
		klog_hex("nikel-adbd: loopctl rc=", (unsigned int)lctl);
		return;
	}
	idx = (int)sc3(SYS_ioctl, lctl, LOOP_CTL_GET_FREE, 0);
	sc1(SYS_close, lctl);
	if (idx < 0) {
		sc1(SYS_close, ffd);
		klog_hex("nikel-adbd: free loop rc=", (unsigned int)idx);
		return;
	}
	{
		char *q = app(dev, "/dev/loop");

		q = appnum(q, idx);
		*q = 0;
	}
	lfd = (int)sc4(SYS_openat, AT_FDCWD, (long)dev, O_RDWR, 0);
	if (lfd < 0) {
		sc1(SYS_close, ffd);
		klog_hex("nikel-adbd: open loop rc=", (unsigned int)lfd);
		return;
	}
	r = sc3(SYS_ioctl, lfd, LOOP_SET_FD, ffd);
	if (r < 0) {
		sc1(SYS_close, lfd);
		sc1(SYS_close, ffd);
		klog_hex("nikel-adbd: set_fd rc=", (unsigned int)r);
		return;
	}
	for (i = 0; i < (int)sizeof(info); i++)
		((unsigned char *)&info)[i] = 0;
	info.lo_offset = 0;
	info.lo_sizelimit = (unsigned long long)sz;
	info.lo_flags = LO_FLAGS_READ_ONLY;
	r = sc3(SYS_ioctl, lfd, LOOP_SET_STATUS64, (long)&info);
	sc1(SYS_close, lfd);
	sc1(SYS_close, ffd);
	klog_hex("nikel-adbd: set_status rc=", (unsigned int)r);
	klog_hex("nikel-adbd: loop index=", (unsigned int)idx);
	sc3(SYS_unlinkat, AT_FDCWD, (long)"/dev/block/adbd", 0);
	sc3(SYS_symlinkat, (long)dev, AT_FDCWD, (long)"/dev/block/adbd");
}

static int copy_file(const char *src, const char *dst)
{
	unsigned char buf[4096];
	int in, out;
	long n;

	in = (int)sc4(SYS_openat, AT_FDCWD, (long)src, O_RDONLY, 0);
	if (in < 0)
		return -1;
	out = (int)sc4(SYS_openat, AT_FDCWD, (long)dst,
			O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out < 0) {
		sc1(SYS_close, in);
		return -1;
	}
	while ((n = sc3(SYS_read, in, (long)buf, sizeof(buf))) > 0) {
		long off = 0;

		while (off < n) {
			long w = sc3(SYS_write, out, (long)buf + off, n - off);

			if (w <= 0) {
				sc1(SYS_close, out);
				sc1(SYS_close, in);
				return -1;
			}
			off += w;
		}
	}
	sc1(SYS_close, out);
	sc1(SYS_close, in);
	return n < 0 ? -1 : 0;
}

static int hash_file_eq(const char *a, const char *b)
{
	char x[96], y[96];
	int i;

	if (read_str(a, x, sizeof(x)) < 64 ||
	    read_str(b, y, sizeof(y)) < 64)
		return 0;
	for (i = 0; i < 64; i++)
		if (x[i] != y[i])
			return 0;
	return 1;
}

static void ensure_policy_inputs(void)
{
	char ver[32], src[200], dst[200];
	char *q;
	const char *cand[] = { "202504", "202404", "202504" };
	int i, n, have_genfs = 0;
	int have_ver = 0;

	n = read_str("/system_raw/system/etc/selinux/plat_sepolicy_vers.txt",
		     ver, sizeof(ver));
	if (n > 0) {
		while (n > 0 && (ver[n - 1] == '\n' || ver[n - 1] == '\r' ||
				 ver[n - 1] == ' ' || ver[n - 1] == '\t'))
			ver[--n] = 0;
		if (n > 0) {
			have_ver = 1;
			klogs("nikel-selinux: mapping version=", ver);
		}
	} else {
		/* Some GSI trees omit plat_sepolicy_vers.txt.  Leave init's
		 * fallback compiler inputs untouched in that case: injecting
		 * a different mapping's genfs file can break compilation. */
		klog("nikel-selinux: no vers file, keeping shipped genfs\n");
	}

	if (have_ver) {
		src[0] = 0;
		q = app(src, "/system_raw/system/etc/selinux/"
			     "plat_sepolicy_genfs_");
		q = app(q, ver);
		q = app(q, ".cil");
		*q = 0;
		if (have(src)) {
			have_genfs = 1;
		} else {
			for (i = 0; i < 3; i++) {
				src[0] = 0;
				q = app(src, "/system_raw/system/etc/selinux/"
					     "plat_sepolicy_genfs_");
				q = app(q, cand[i]);
				q = app(q, ".cil");
				*q = 0;
				if (!have(src))
					continue;
				dst[0] = 0;
				q = app(dst, "/system_root/system/etc/"
					    "selinux/plat_sepolicy_genfs_");
				q = app(q, ver);
				q = app(q, ".cil");
				*q = 0;
				if (copy_file(src, dst) == 0) {
					klogs("nikel-selinux: copied genfs fallback ",
					      cand[i]);
					have_genfs = 1;
				}
				break;
			}
		}
		if (!have_genfs)
			klog("nikel-selinux: no matching genfs input\n");
	}

	klog_hex("nikel-selinux: plat CIL present=",
		 (unsigned int)have("/system_raw/system/etc/selinux/plat_sepolicy.cil"));
	klog_hex("nikel-selinux: plat mapping present=",
		 (unsigned int)have("/system_raw/system/etc/selinux/mapping/202404.cil"));
	klog_hex("nikel-selinux: system_ext CIL present=",
		 (unsigned int)have("/system_raw/system/system_ext/etc/selinux/system_ext_sepolicy.cil"));
	klog_hex("nikel-selinux: product CIL present=",
		 (unsigned int)have("/system_raw/system/product/etc/selinux/product_sepolicy.cil"));
	klog_hex("nikel-selinux: secilc present=",
		 (unsigned int)have("/system_raw/system/bin/secilc"));
	klog_hex("nikel-selinux: vendor CIL present=",
		 (unsigned int)have("/vendor-ramdisk/etc/selinux/vendor_sepolicy.cil"));
}

static void choose_precompiled_policy(void)
{
	static const char *gsi[] = {
		"/system_raw/system/etc/selinux/plat_sepolicy_and_mapping.sha256",
		"/system_raw/system/system_ext/etc/selinux/system_ext_sepolicy_and_mapping.sha256",
		"/system_raw/system/product/etc/selinux/product_sepolicy_and_mapping.sha256",
	};
	static const char *canon[] = {
		"/vendor-ramdisk/etc/selinux/precompiled_sepolicy.plat_sepolicy_and_mapping.sha256",
		"/vendor-ramdisk/etc/selinux/precompiled_sepolicy.system_ext_sepolicy_and_mapping.sha256",
		"/vendor-ramdisk/etc/selinux/precompiled_sepolicy.product_sepolicy_and_mapping.sha256",
	};
	static const char *alt[] = {
		"/vendor-ramdisk/etc/selinux/precompiled_sepolicy.erofs.plat_sepolicy_and_mapping.sha256",
		"/vendor-ramdisk/etc/selinux/precompiled_sepolicy.erofs.system_ext_sepolicy_and_mapping.sha256",
		"/vendor-ramdisk/etc/selinux/precompiled_sepolicy.erofs.product_sepolicy_and_mapping.sha256",
	};
	int i, ok = 1;

	for (i = 0; i < 3; i++)
		if (!hash_file_eq(gsi[i], alt[i]))
			ok = 0;
	if (!ok) {
		klog("nikel-gsi: keep default precompiled policy\n");
		return;
	}
	if (copy_file("/vendor-ramdisk/etc/selinux/precompiled_sepolicy.erofs",
		      "/vendor-ramdisk/etc/selinux/precompiled_sepolicy") < 0) {
		klog("nikel-gsi: EROFS policy copy failed\n");
		return;
	}
	for (i = 0; i < 3; i++)
		copy_file(alt[i], canon[i]);
	klog("nikel-gsi: selected EROFS precompiled policy\n");
}

static const char *gsi_root_fs(int part)
{
	unsigned char magic[4] = { 0, 0, 0, 0 };
	char dev[64];
	int fd;
	long n;

	part_path(part, dev);
	fd = (int)sc4(SYS_openat, AT_FDCWD, (long)dev, O_RDONLY, 0);
	if (fd < 0)
		return "ext4";
	n = sc4(SYS_pread64, fd, (long)magic, sizeof(magic), 1024);
	sc1(SYS_close, fd);
	if (n == (long)sizeof(magic) &&
	    magic[0] == 0xe2 && magic[1] == 0xe1 &&
	    magic[2] == 0xf5 && magic[3] == 0xe0)
		return "erofs";
	return "ext4";
}

static int gsi_boot(void)
{
	char dev[64], fstab[512];
	int syspart, datapart, cachepart, metapart, i;
	long r;

	syspart = find_part("system");
	klog_hex("nikel-gsi: system part=", (unsigned int)syspart);
	if (!syspart)
		return -1;
	probe_gsi_root_inode(syspart);
	datapart = find_part("userdata");
	if (!datapart)
		datapart = find_part("data");
	cachepart = find_part("cache");
	metapart = find_part("metadata");
	klog_hex("nikel-gsi: userdata part=", (unsigned int)datapart);
	klog_hex("nikel-gsi: cache part=", (unsigned int)cachepart);
	klog_hex("nikel-gsi: metadata part=", (unsigned int)metapart);

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_raw", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/overlay", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root", 0755);

	part_path(syspart, dev);
	{
		const char *fstype = gsi_root_fs(syspart);

		klog("nikel-gsi: system fs ");
		klog(fstype);
		klog("\n");
		for (i = 0; i < 5; i++) {
			r = sc5(SYS_mount, (long)dev, (long)"/system_raw",
				(long)fstype, MS_RDONLY | MS_NOSUID | MS_NODEV,
				0);
			klog_hex("nikel-gsi: mount system rc=",
				 (unsigned int)r);
			if (r == 0)
				break;
			write_file("/proc/sys/vm/drop_caches", "3");
			sleep_ms(1000);
		}
	}
	if (r < 0)
		return -1;

	r = sc5(SYS_mount, (long)"tmpfs", (long)"/overlay", (long)"tmpfs",
		0, (long)"mode=0755");
	klog_hex("nikel-gsi: mount overlay tmpfs rc=", (unsigned int)r);
	if (r < 0)
		return -1;
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/overlay/upper", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/overlay/work", 0755);

	r = sc5(SYS_mount, (long)"overlay", (long)"/system_root",
		(long)"overlay", 0,
		(long)"lowerdir=/system_raw,upperdir=/overlay/upper,workdir=/overlay/work");
	klog_hex("nikel-gsi: mount overlay rc=", (unsigned int)r);
	if (r < 0)
		return -1;

	filter_apexd_rc();
	filter_vold_rc();
	filter_no_reboot_rc("bpfloader.rc");
	filter_no_reboot_rc("netbpfload.rc");
	filter_sf_rc();
	filter_init_rc();
	/* No vendor KeyMint HAL: keystore2 aborts (signal 6) and vold retries
	 * android.security.maintenance once a second, flooding kmsg and
	 * stealing eMMC bandwidth from apexd's .capex decompression.  All vdc
	 * calls are skipped in the init.rc overlay and /data is mounted by the
	 * first stage, so neither service is needed for this bring-up pass. */
	/* Phase 3: vold and the full apexd activation are enabled.  keystore2
	 * stays disabled for now: without a vendor KeyMint HAL it aborts and
	 * restart-loops; vold only needs it for encrypted /data, and /data is
	 * plain ext4 mounted by the first stage (vdc calls are still skipped). */
	/* keystore2 is enabled again now that the software KeyMint HAL is in
	 * /vendor. */
	/* The emulator goldfish/ranchu audio HAL is installed on the cust
	 * partition and bind-mounted by init.mt6797.rc.  Keep the GSI
	 * audioserver.rc intact so init can start audioserver normally. */

	/* The GSI vendor init rc runs "mount_all /fstab.mt6797" on fs. */
	{
		const char *datfs, *cachefs, *metafs;
		char *p = fstab;

		datfs = datapart ? part_fstype(datapart) : 0;
		cachefs = cachepart ? part_fstype(cachepart) : 0;
		metafs = metapart ? part_fstype(metapart) : 0;
		klogs("nikel-gsi: data fs=", datfs ? datfs : "unformatted");
		klogs("nikel-gsi: metadata fs=", metafs ? metafs : "unformatted");
		if (datfs) {
			p = app(p, "/dev/mmcblk0p");
			p = appnum(p, datapart);
			p = app(p, " /data ");
			p = app(p, datfs);
			p = app(p, " noatime,nosuid,nodev,barrier=1 wait,first_stage_mount\n");
		} else {
			p = app(p, "tmpfs /data tmpfs noatime,nosuid,nodev");
			p = app(p, ",size=2G,mode=0771,uid=1000,gid=1000\n");
			klog("nikel-gsi: userdata not ext4, using volatile tmpfs /data\n");
		}
		if (cachepart && cachefs) {
			p = app(p, "/dev/mmcblk0p");
			p = appnum(p, cachepart);
			p = app(p, " /cache ");
			p = app(p, cachefs);
			p = app(p, " noatime,nosuid,nodev\n");
		}
		if (metapart && metafs) {
			p = app(p, "/dev/mmcblk0p");
			p = appnum(p, metapart);
			p = app(p, " /metadata ");
			p = app(p, metafs);
			p = app(p, " noatime,nosuid,nodev wait,first_stage_mount\n");
		}
		/* Android's init needs a /misc fstab entry to write the BCB for
		 * reboot,recovery; without it HandlePowerctlMessage returns
		 * early and the reboot is ignored.  nikel has no misc
		 * partition; use MTK's para partition (its boot-mode data is at
		 * 0x1000, while the 2 KiB BCB is at offset 0).  LK still takes
		 * the recovery target from the RTC marker set by the kernel
		 * reboot notifier. */
		p = app(p, "/misc-bcb /misc emmc defaults defaults\n");
		*p = 0;
		write_file("/system_root/fstab.mt6797", fstab);
		write_file("/vendor-ramdisk/etc/fstab.mt6797", fstab);
		ensure_policy_inputs();
		choose_precompiled_policy();
		create_zero_file("/system_root/misc-bcb", 2048);
		klog("nikel-gsi: wrote root and vendor fstab copies\n");

		/* Mount userdata in first stage so second-stage mount_all sees an
		 * already-mounted first_stage_mount entry and does not invoke the
		 * incompatible GSI e2fsck binary. */
		sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/data", 0755);
		if (datfs) {
			part_path(datapart, dev);
			r = sc5(SYS_mount, (long)dev, (long)"/system_root/data",
				(long)datfs,
				MS_NOSUID | MS_NODEV | MS_NOATIME, 0);
			klog_hex("nikel-gsi: first-stage data mount rc=", (unsigned int)r);
			if (r == 0) {
				/* apexd-bootstrap decompresses .capex files into
				 * /data before init's on-post-fs-data mkdirs run.
				 * These dirs predate policy load, so filter_init_rc()
				 * restorecon's /data/apex and /data/misc/apexdata
				 * before restarting apexd. */
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/data/apex", 0755);
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/data/apex/decompressed", 0755);
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/data/apex/active", 0755);
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/data/apex/sessions", 0755);
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/data/misc", 0755);
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/data/misc/apexdata", 0755);
			}
		} else {
			r = sc5(SYS_mount, (long)"tmpfs", (long)"/system_root/data",
				(long)"tmpfs", 0, (long)"size=2G,mode=0771,uid=1000,gid=1000");
			klog_hex("nikel-gsi: first-stage tmpfs data rc=", (unsigned int)r);
		}

		/* apexd (bootstrap and main) needs /metadata/apex before
		 * init's "on fs" mkdirs run; mount the 32 MiB metadata
		 * partition in first stage like a normal Android fstab. */
		if (metafs) {
			sc3(SYS_mkdirat, AT_FDCWD,
			    (long)"/system_root/metadata", 0755);
			part_path(metapart, dev);
			r = sc5(SYS_mount, (long)dev,
				(long)"/system_root/metadata", (long)metafs,
				MS_NOSUID | MS_NODEV | MS_NOATIME, 0);
			klog_hex("nikel-gsi: first-stage metadata mount rc=",
				 (unsigned int)r);
			if (r == 0) {
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/metadata/apex", 0755);
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/metadata/apex/active",
				    0755);
				sc3(SYS_mkdirat, AT_FDCWD,
				    (long)"/system_root/metadata/apex/sessions",
				    0755);
			}
		}
	}

	adbd_loop_setup();

	/* Present the ramdisk vendor tree and standard kernel filesystems. */
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/pts", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/socket", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/__properties__", 0755);
	sc5(SYS_mount, (long)"devpts", (long)"/dev/pts", (long)"devpts", 0, 0);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/sys/fs/selinux", 0755);
	sc5(SYS_mount, (long)"selinuxfs", (long)"/sys/fs/selinux",
	    (long)"selinuxfs", 0, 0);

	/* Mount points that Android's second stage expects to exist. */
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/mnt/vendor", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/mnt/product", 0755);

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/system_raw", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/system_root/overlay", 0755);
	sc5(SYS_mount, (long)"/vendor-ramdisk", (long)"/system_root/vendor",
	    0, MS_BIND, 0);

	gsi_read_selftest();
	block_read_test();
	loop_selftest();
	/* Do NOT run the stock apexd here in the normal boot path: device-mapper
	 * devices are global, so the probe leaves com.android.* dm entries
	 * behind and init's apexd-bootstrap then fails DM_DEV_CREATE with
	 * EBUSY.  apexd_probe() remains available for a dedicated diagnostic
	 * image only. */

	namespace_probe();
	klog("nikel-gsi: handing off to system/bin/init selinux_setup\n");
	klog("nikel-gsi: system partition is mounted read-only, overlay is volatile\n");

	klog("nikel-gsi: keeping ACM gadget for diagnostic console\n");

	{
		static char *argv[] = { "/system/bin/init", "selinux_setup", 0 };
		static char *envp[] = {
			"PATH=/system/bin:/system/xbin",
			"ANDROID_ROOT=/system",
			"ANDROID_DATA=/data",
			0
		};

		/* Android SwitchRoot: move old-root submounts under the new
		 * root, then move the new root onto /.  pivot_root cannot replace
		 * the initramfs rootfs on this boot path. */
		{
			static const char *from[] = {
				"/dev", "/proc", "/sys", "/system_raw", "/overlay"
			};
			static const char *to[] = {
				"/system_root/dev", "/system_root/proc", "/system_root/sys",
				"/system_root/system_raw", "/system_root/overlay"
			};
			int j;

			for (j = 0; j < 5; j++) {
				r = sc5(SYS_mount, (long)from[j], (long)to[j], 0,
					MS_MOVE, 0);
				klog_hex("nikel-gsi: move mount rc=", (unsigned int)r);
				if (r < 0)
					return -1;
			}
		}
		r = sc1(SYS_chdir, (long)"/system_root");
		klog_hex("nikel-gsi: chdir new root rc=", (unsigned int)r);
		if (r < 0)
			return -1;
		r = sc5(SYS_mount, (long)"/system_root", (long)"/", 0, MS_MOVE, 0);
		klog_hex("nikel-gsi: move root rc=", (unsigned int)r);
		if (r < 0)
			return -1;
		r = sc1(SYS_chroot, (long)".");
		klog_hex("nikel-gsi: chroot new root rc=", (unsigned int)r);
		if (r < 0)
			return -1;
		sc1(SYS_chdir, (long)"/");
		/* init mounts a fresh tmpfs over /apex during
		 * SetupMountNamespaces(), so pre-mounting APEXes here is
		 * pointless.  The bootstrap set is mounted by
		 * apexd-bootstrap; the init.rc overlay waits for
		 * apexd.status=ready before running linkerconfig. */
		sc3(SYS_execve, (long)"/system/bin/init", (long)argv, (long)envp);
	}
	klog("nikel-gsi: exec failed, falling back to console\n");
	return -1;
}


#include "nikel_tianma_lcm.h"

/* ---------------------------------------------------------------------
 * Display: RDMA0 -> DSI0 scan-out for the simple-framebuffer at 0x5e605000.
 *
 * LK leaves DSI0, the MIPI PHY and the NT35532 panel running, but stops
 * RDMA0.  The bare-metal re-program below copies the 3.18 BSP:
 *
 *   ddp_rdma_ex.c:131-168  rdma_reset()        soft reset, 0x700==0x100
 *   ddp_rdma_ex.c:471-578  rdma_config()       size/format/addr/pitch/bg
 *   ddp_rdma_ex.c:237-437  rdma_set_ultra_l()  GMC/FIFO/SODI/DVFS thresholds
 *   ddp_rdma_ex.c:96-115   rdma_start()        engine enable
 *   primary_display.c:3307 disp_lcm_init()     panel 0x11/0x29 after DSI start
 *   nt35532_fhd_boe_vdo_lcm.c:783-788          sleep-out/display-on tail
 *   nt35532_fhd_boe_vdo_lcm.c:1593-1615        lcm_setbacklight_cmdq()
 *
 * The old code wrote SIZE_CON/MEM_CON/PITCH/START/FIFO and GLOBAL_CON but
 * never MEM_GMC_SETTING_0..2 (0x30/0x34/0x3c) nor the SODI/DVFS watermarks.
 * Without the GMC watermarks the RDMA FIFO has no memory-request thresholds:
 * it scans for a short while and then underruns permanently, and the output
 * is the black background.  Linux has no RDMA0/DSI0 interrupt handler, so
 * both blocks are masked and their latched status is cleared.
 */
#define NIKEL_MMSYS_BASE	0x14000000UL
#define NIKEL_RDMA0_BASE	0x1400f000UL
#define NIKEL_DSI0_BASE		0x1401c000UL
#define NIKEL_MIPITX_BASE	0x10215000UL

/* RDMA0 registers, ddp_reg.h:2400-2440. */
#define RDMA_INT_ENABLE		0x000
#define RDMA_INT_STATUS		0x004
#define RDMA_GLOBAL_CON		0x010
#define RDMA_SIZE_CON_0		0x014
#define RDMA_SIZE_CON_1		0x018
#define RDMA_MEM_CON		0x024
#define RDMA_SRC_PITCH		0x02c
#define RDMA_GMC_SETTING_0	0x030
#define RDMA_GMC_SETTING_1	0x034
#define RDMA_MEM_SLOW_CON	0x038
#define RDMA_GMC_SETTING_2	0x03c
#define RDMA_FIFO_CON		0x040
#define RDMA_BG_CON_0		0x0a0
#define RDMA_BG_CON_1		0x0a4
#define RDMA_THRESHOLD_SODI	0x0a8
#define RDMA_THRESHOLD_DVFS	0x0ac
#define RDMA_SRAM_SEL		0x0b0
#define RDMA_MEM_START_ADDR	0xf00
#define RDMA_OUT_P_CNT		0x0f8
#define RDMA_OUT_LINE_CNT	0x0fc

/* DSI0 registers, ddp_reg.h:905-955. */
#define DSI_START		0x000
#define DSI_INTEN		0x008
#define DSI_INTSTA		0x00c
#define DSI_MODE_CTRL		0x014
#define DSI_PHY_LCCON		0x104
#define DSI_VM_CMD_CON		0x130

/* /dev/fb0 identity, read with FBIOGET_* at first stage.  The RDMA must
 * scan the same physical buffer the composer writes; do not assume the
 * simplefb address/size from the DT. */
#define FBIOGET_VSCREENINFO	0x4600
#define FBIOGET_FSCREENINFO	0x4602

struct fb_bitfield {
	unsigned int offset;
	unsigned int length;
	unsigned int msb_right;
};

struct fb_var_screeninfo {
	unsigned int xres;
	unsigned int yres;
	unsigned int xres_virtual;
	unsigned int yres_virtual;
	unsigned int xoffset;
	unsigned int yoffset;
	unsigned int bits_per_pixel;
	unsigned int grayscale;
	struct fb_bitfield red;
	struct fb_bitfield green;
	struct fb_bitfield blue;
	struct fb_bitfield transp;
	unsigned int nonstd;
	unsigned int activate;
	unsigned int height;
	unsigned int width;
	unsigned int accel_flags;
	unsigned int pixclock;
	unsigned int left_margin;
	unsigned int right_margin;
	unsigned int upper_margin;
	unsigned int lower_margin;
	unsigned int hsync_len;
	unsigned int vsync_len;
	unsigned int sync;
	unsigned int vmode;
	unsigned int rotate;
	unsigned int colorspace;
	unsigned int reserved[4];
};

struct fb_fix_screeninfo {
	char id[16];
	unsigned long smem_start;
	unsigned int smem_len;
	unsigned int type;
	unsigned int type_aux;
	unsigned int visual;
	unsigned short xpanstep;
	unsigned short ypanstep;
	unsigned short ywrapstep;
	unsigned int line_length;
	unsigned long mmio_start;
	unsigned int mmio_len;
	unsigned int accel;
	unsigned short capabilities;
	unsigned short reserved[2];
};

struct nikel_fb_mode {
	unsigned int width;
	unsigned int height;
	unsigned int pitch;
	unsigned int bpp;
	unsigned int xoffset;
	unsigned int yoffset;
	unsigned long smem_start;
	unsigned int smem_len;
};

static int fb_get_mode(struct nikel_fb_mode *m)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/fb0", O_RDWR, 0);
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;

	if (fd < 0)
		return -1;
	if (sc3(SYS_ioctl, fd, FBIOGET_VSCREENINFO, (long)&var) < 0 ||
	    sc3(SYS_ioctl, fd, FBIOGET_FSCREENINFO, (long)&fix) < 0) {
		sc1(SYS_close, fd);
		return -1;
	}
	m->width = var.xres;
	m->height = var.yres;
	m->pitch = fix.line_length;
	m->bpp = var.bits_per_pixel;
	m->xoffset = var.xoffset;
	m->yoffset = var.yoffset;
	m->smem_start = fix.smem_start;
	m->smem_len = fix.smem_len;
	sc1(SYS_close, fd);
	return m->width && m->height && m->pitch ? 0 : -1;
}

#define NIKEL_FB_PA		0x5e605000UL

/* DCS short write with one parameter through the video-mode command
 * window.  This is mtk_dsi.c:1188-1211 (mainline) and
 * ddp_dsi.c:2254-2345 + 1969-1981 (vendor): program VM_CMD_CON, clear
 * VM_CMD_DONE, pulse VM_CMD_START, poll VM_CMD_DONE, drop the trigger. */
static void disp_dsi_vm_write(volatile unsigned int *D, unsigned int cmd,
			      unsigned int data)
{
	unsigned int con, s;
	int i;

	con = (1u << 0) | (1u << 5) |		/* VM_CMD_EN|TS_VFP_EN */
	      (0x15u << 8) |			/* DCS short write, 1 param */
	      (cmd << 16) | (data << 24);
	D[DSI_VM_CMD_CON / 4] = con;

	D[DSI_INTSTA / 4] &= ~(1u << 5);	/* clear VM_CMD_DONE */
	s = D[DSI_START / 4];
	D[DSI_START / 4] = s & ~(1u << 16);
	D[DSI_START / 4] = s | (1u << 16);
	for (i = 0; i < 100; i++) {
		if (D[DSI_INTSTA / 4] & (1u << 5))
			break;
		sleep_ms(1);
	}
	D[DSI_START / 4] &= ~(1u << 16);
}

/* Send one DSI short write through the video-mode command window.
 * Commands below 0xb0 are DCS writes, the rest generic writes (the same
 * split as the mainline panel driver and vendor LCM util). */
static int disp_dsi_vm_send(volatile unsigned int *D, unsigned int cmd,
			    unsigned int count, unsigned int data, int generic)
{
	unsigned int con, s, dtype;
	int i;

	if (generic)
		dtype = count ? 0x23u : 0x13u;
	else
		dtype = count ? 0x15u : 0x05u;
	con = (1u << 0) | (1u << 5) |
	      (dtype << 8) |
	      ((cmd & 0xffu) << 16) |
	      ((count ? (data & 0xffu) : 0u) << 24);
	D[DSI_VM_CMD_CON / 4] = con;

	D[DSI_INTSTA / 4] &= ~(1u << 5);
	s = D[DSI_START / 4];
	D[DSI_START / 4] = s & ~(1u << 16);
	D[DSI_START / 4] = s | (1u << 16);
	for (i = 0; i < 10; i++) {
		if (D[DSI_INTSTA / 4] & (1u << 5))
			break;
		sleep_ms(1);
	}
	D[DSI_START / 4] &= ~(1u << 16);
	return i < 10 ? 0 : -1;
}

/* 0 = BOE NT35532, 1 = Tianma NT35596 phantom, 2 = Tianma phantom_2. */
static int disp_panel_kind(void)
{
	char cmd[512];

	cmd[0] = 0;

	/* The p21 kexec command line does not carry LK's "lcm=1-..." bootarg;
	 * that value lives in LK's /chosen/bootargs property.  Fall back to
	 * /proc/cmdline for boot paths that pass it through directly. */
	if (read_str("/sys/firmware/devicetree/base/chosen/bootargs", cmd,
		     sizeof(cmd)) <= 0 &&
	    read_str("/proc/device-tree/chosen/bootargs", cmd, sizeof(cmd)) <= 0)
		read_str("/proc/cmdline", cmd, sizeof(cmd));
	if (!cmd[0])
		return 0;
	if (str_has(cmd, "phantom_2"))
		return 2;
	if (str_has(cmd, "nt35596") || str_has(cmd, "tianma"))
		return 1;
	return 0;
}

/*
 * Tianma NT35596 panel bring-up, ported from the known-good nikel 3.18
 * LCM driver (moved/lcm/RedmiNote4-nikel-LineageOS15.1).  LK has already
 * enabled the TPS65132 bias rails; keep the ENP/ENN pins high, issue the
 * panel reset pulses and push the verified 497-row initialization table
 * through the video-mode VM command window.
 */
static int disp_tianma_init(volatile unsigned int *D, int kind)
{
	unsigned int i, fails = 0;
	const struct nikel_lcm_init *table;
	unsigned int rows;

	if (!gpio)
		gpio = map_phys(0x10005000UL);
	if (!gpio) {
		klog("nikel-disp: tianma GPIO map failed\n");
	} else {
		/* ENP GPIO87, ENN GPIO108 (already high from LK). */
		gpio_mode(87, 0);
		gpio_dir(87, 1);
		gpio_set(87, 1);
		sleep_ms(12);
		gpio_mode(108, 0);
		gpio_dir(108, 1);
		gpio_set(108, 1);
		sleep_ms(12);

		/* RST GPIO180: stock lcm_init pulse sequence. */
		gpio_mode(180, 0);
		gpio_dir(180, 1);
		gpio_set(180, 1);
		sleep_ms(20);
		gpio_set(180, 0);
		sleep_ms(20);
		gpio_set(180, 1);
		sleep_ms(50);
		gpio_set(180, 0);
		sleep_ms(50);
		gpio_set(180, 1);
		sleep_ms(50);
	}

	if (kind == 2) {
		table = nikel_tianma2_init;
		rows = sizeof(nikel_tianma2_init) /
		       sizeof(nikel_tianma2_init[0]);
	} else {
		table = nikel_tianma_init;
		rows = sizeof(nikel_tianma_init) /
		       sizeof(nikel_tianma_init[0]);
	}
	for (i = 0; i < rows; i++) {
		const struct nikel_lcm_init *r = &table[i];

		if (r->delay_ms) {
			sleep_ms(r->delay_ms);
			continue;
		}
		if (disp_dsi_vm_send(D, r->cmd, r->count, r->data,
				     r->cmd >= 0xb0))
			fails++;
	}
	if (kind == 2) {
		/* table ends after sleep-out; display on once video runs */
		if (disp_dsi_vm_send(D, 0x29, 0, 0, 0))
			fails++;
		sleep_ms(20);
	}
	klog("nikel-disp: tianma init table pushed\n");
	return fails;
}

/* RDMA watermark profile.  The mainline four-field GMC0 value 0x40402020
 * does not stick on this register: bits 30 and 13 read back as 0 and the
 * register returns 0x00400020.  The vendor rdma_set_ultra_l() fields
 * (0x00c400a8 / 0x00a80070 / 0xff, plus SODI/DVFS) read back exactly, so
 * use those valid fields.  Keep the mainline 70%-of-512 FIFO threshold
 * (0x166) for DSI headroom. */
static void disp_rdma_program(volatile unsigned int *R, unsigned int addr,
			      unsigned int width, unsigned int height,
			      unsigned int pitch, unsigned int bpp, int use_sram,
			      int mmsys_450)
{
	unsigned int v;
	int i;

	/* rdma_reset(): ddp_rdma_ex.c:131-168, mtk_disp_rdma.c:190-204.
	 * Always start from the idle state once, at the initial disp_start().
	 * There is deliberately no later re-arm: re-programming this block
	 * while the live video engine is running wedged the first stage. */
	v = R[RDMA_GLOBAL_CON / 4];
	R[RDMA_GLOBAL_CON / 4] = v | (1u << 4);
	for (i = 0; i < 2000; i++) {
		v = R[RDMA_GLOBAL_CON / 4];
		if ((v & 0x700) != 0x100)
			break;
		sleep_ms(1);
	}
	R[RDMA_GLOBAL_CON / 4] = v & ~(1u << 4);
	for (i = 0; i < 2000; i++) {
		v = R[RDMA_GLOBAL_CON / 4];
		if ((v & 0x700) == 0x100)
			break;
		sleep_ms(1);
	}

	/* rdma_config(): ddp_rdma_ex.c:537-575. */
	R[RDMA_SIZE_CON_0 / 4] = width;
	R[RDMA_SIZE_CON_1 / 4] = height;
	R[RDMA_MEM_CON / 4] = (bpp == 16) ? 0x00 : 0x20;
	R[RDMA_SRC_PITCH / 4] = pitch;
	R[RDMA_MEM_START_ADDR / 4] = addr;
	R[RDMA_BG_CON_0 / 4] = 0;
	R[RDMA_BG_CON_1 / 4] = 0;

	/* Vendor rdma_set_ultra_l() GMC fields (ddp_rdma_ex.c:410-438).
	 * The mainline 0x40402020 does NOT stick on this register: the
	 * hardware drops bits 30 and 13 and reads back 0x00400020.  The
	 * vendor 0x00c400a8 / 0x00a80070 / 0xff read back exactly, so use
	 * those valid fields.
	 *
	 * The dynamic-UI stall points at memory latency, not the layer
	 * format.  Use the vendor is_wrot_sram=1 layout: SRAM_SEL=1 and a
	 * 2048-entry FIFO (0x880000a8, threshold 168) instead of the
	 * 512-entry DRAM FIFO.  WROT is not used on this path, so RDMA0
	 * can take the shared SRAM.  SODI high is the vendor value for
	 * fifo_valid_size=2048 (1985). */
	R[RDMA_GMC_SETTING_0 / 4] = 0x00c400a8;
	R[RDMA_GMC_SETTING_1 / 4] = 0x00a80070;
	R[RDMA_GMC_SETTING_2 / 4] = 0x000000ff;
	R[RDMA_MEM_SLOW_CON / 4] = 0;		/* slow mode off */
	if (use_sram) {
		R[RDMA_FIFO_CON / 4] = 0x880000a8; /* SRAM 2048, preultra 168 */
		R[RDMA_THRESHOLD_SODI / 4] =
			mmsys_450 ? 0x07c1007c : 0x07dc007c;
		R[RDMA_SRAM_SEL / 4] = 1;
	} else {
		R[RDMA_FIFO_CON / 4] = 0x82000166; /* DRAM 512, 70% */
		R[RDMA_THRESHOLD_SODI / 4] =
			mmsys_450 ? 0x01c1007c : 0x01dc007c;
		R[RDMA_SRAM_SEL / 4] = 0;
	}
	R[RDMA_THRESHOLD_DVFS / 4] = 0x00a900a8;

	/* No Linux handler: clear latched status and mask. */
	R[RDMA_INT_STATUS / 4] = 0;
	R[RDMA_INT_ENABLE / 4] = 0;

	/* Memory mode + engine enable. */
	R[RDMA_GLOBAL_CON / 4] = 3;
}

/* Safe, no-MMIO clock probe: read the kernel's clk_summary and log the
 * display-related lines.  This tells us whether mm_sel is the vendor's
 * 450 MHz assumption or a slower topckgen parent. */
static unsigned char clkbuf[65536];

static int clk_summary_load(void)
{
	int n;

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/sys/kernel/debug", 0755);
	sc5(SYS_mount, (long)"debugfs", (long)"/sys/kernel/debug",
	    (long)"debugfs", 0, 0);
	n = read_all("/sys/kernel/debug/clk/clk_summary", clkbuf,
		      (int)sizeof(clkbuf) - 1);
	if (n > 0)
		clkbuf[n] = 0;
	return n;
}

/* First decimal run >= 100 MHz on the matching clk_summary line. */
static unsigned int clk_rate_of(const char *name)
{
	int n = clk_summary_load();
	int i, start;

	if (n <= 0)
		return 0;
	for (i = 0; i < n; ) {
		start = i;
		while (i < n && clkbuf[i] != '\n')
			i++;
		if (i < n) {
			clkbuf[i] = 0;
			i++;
		}
		if (str_has((char *)clkbuf + start, name)) {
			char *p = (char *)clkbuf + start;

			while (*p) {
				if (*p >= '0' && *p <= '9') {
					unsigned int v = 0;
					char *q = p;

					while (*q >= '0' && *q <= '9') {
						v = v * 10 +
						    (unsigned int)(*q - '0');
						q++;
					}
					if (v >= 100000000u)
						return v;
					p = q;
				} else
					p++;
			}
		}
	}
	return 0;
}

/* Try to move mm_sel to the 450 MHz IMGPLL parent through the clock
 * framework (debugfs clk knobs, no MMIO).  If that does not yield a high
 * rate, revert to syspll1_d2 and use the 325 MHz watermark profile. */
static unsigned int disp_set_mmsys_clock(void)
{
	unsigned int rate;

	rate = clk_rate_of("mm_sel");
	klog_hex("nikel-clk: mm_sel before=", rate);
	if (rate >= 400000000u)
		return rate;

	write_str("/sys/kernel/debug/clk/imgpll_ck/clk_prepare_enable", "1");
	write_str("/sys/kernel/debug/clk/mm_sel/clk_parent", "imgpll_ck");
	rate = clk_rate_of("mm_sel");
	klog_hex("nikel-clk: mm_sel after imgpll=", rate);
	if (rate >= 400000000u)
		return rate;

	write_str("/sys/kernel/debug/clk/mm_sel/clk_parent", "syspll1_d2");
	rate = clk_rate_of("mm_sel");
	klog_hex("nikel-clk: mm_sel reverted=", rate);
	return rate;
}

static void disp_log_clocks(void)
{
	int n = clk_summary_load();
	int i, start;

	if (n <= 0) {
		klog_hex("nikel-clk: clk_summary rc=", (unsigned int)n);
		return;
	}
	for (i = 0; i < n; ) {
		start = i;
		while (i < n && clkbuf[i] != '\n')
			i++;
		if (i < n) {
			clkbuf[i] = 0;
			i++;
		}
		if (str_has((char *)clkbuf + start, "mm_sel") ||
		    str_has((char *)clkbuf + start, "imgpll") ||
		    str_has((char *)clkbuf + start, "syspll1_d2") ||
		    str_has((char *)clkbuf + start, "univpll1_d2") ||
		    str_has((char *)clkbuf + start, "dsi0") ||
		    str_has((char *)clkbuf + start, "mipi"))
			klogs((char *)clkbuf + start, "\n");
	}
}

static void disp_regs_dump(void)
{
	volatile unsigned int *M = map_phys(NIKEL_MMSYS_BASE);
	volatile unsigned int *R = map_phys(NIKEL_RDMA0_BASE);
	volatile unsigned int *D = map_phys(NIKEL_DSI0_BASE);
	volatile unsigned int *T = map_phys(NIKEL_MIPITX_BASE);

	if (!M || !R || !D || !T) {
		klog_hex("nikel-disp: dump map M=", (unsigned int)(unsigned long)M);
		klog_hex("nikel-disp: dump map R=", (unsigned int)(unsigned long)R);
		klog_hex("nikel-disp: dump map D=", (unsigned int)(unsigned long)D);
		klog_hex("nikel-disp: dump map T=", (unsigned int)(unsigned long)T);
		return;
	}
	klog_hex("nikel-disp: mmsys+090=", M[0x090 / 4]);
	klog_hex("nikel-disp: mmsys+098=", M[0x098 / 4]);
	klog_hex("nikel-disp: mmsys+0a0=", M[0x0a0 / 4]);
	klog_hex("nikel-disp: rdma_con=", R[RDMA_GLOBAL_CON / 4]);
	klog_hex("nikel-disp: rdma_size0=", R[RDMA_SIZE_CON_0 / 4]);
	klog_hex("nikel-disp: rdma_size1=", R[RDMA_SIZE_CON_1 / 4]);
	klog_hex("nikel-disp: rdma_memcon=", R[RDMA_MEM_CON / 4]);
	klog_hex("nikel-disp: rdma_pitch=", R[RDMA_SRC_PITCH / 4]);
	klog_hex("nikel-disp: rdma_gmc0=", R[RDMA_GMC_SETTING_0 / 4]);
	klog_hex("nikel-disp: rdma_gmc1=", R[RDMA_GMC_SETTING_1 / 4]);
	klog_hex("nikel-disp: rdma_gmc2=", R[RDMA_GMC_SETTING_2 / 4]);
	klog_hex("nikel-disp: rdma_fifo=", R[RDMA_FIFO_CON / 4]);
	klog_hex("nikel-disp: rdma_inten=", R[RDMA_INT_ENABLE / 4]);
	klog_hex("nikel-disp: rdma_intsta=", R[RDMA_INT_STATUS / 4]);
	klog_hex("nikel-disp: rdma_mem=", R[RDMA_MEM_START_ADDR / 4]);
	klog_hex("nikel-disp: rdma_out_line=", R[RDMA_OUT_LINE_CNT / 4]);
	klog_hex("nikel-disp: dsi_start=", D[DSI_START / 4]);
	klog_hex("nikel-disp: dsi_mode=", D[DSI_MODE_CTRL / 4]);
	klog_hex("nikel-disp: dsi_intsta=", D[DSI_INTSTA / 4]);
	klog_hex("nikel-disp: dsi_lccon=", D[DSI_PHY_LCCON / 4]);
	klog_hex("nikel-disp: mipi_tx+00=", T[0x000 / 4]);
	klog_hex("nikel-disp: mipi_tx+04=", T[0x004 / 4]);
}

static void disp_start(void)
{
	struct nikel_fb_mode m;
	unsigned int addr = (unsigned int)NIKEL_FB_PA;
	unsigned int width = 1080, height = 1920, pitch = 4320, bpp = 32;
	unsigned int mmsys_rate;
	int mmsys_450;
	int panel_kind = disp_panel_kind();
	int lk_dsi_mode = 0;
	int tianma;
	volatile unsigned int *M = map_phys(NIKEL_MMSYS_BASE);
	volatile unsigned int *R = map_phys(NIKEL_RDMA0_BASE);
	volatile unsigned int *D = map_phys(NIKEL_DSI0_BASE);

	/* Program RDMA for the buffer /dev/fb0 actually exposes.  The
	 * composer opens the same node; hard-coding the DT address hides a
	 * mismatch between the scan-out buffer and the composed UI. */
	if (fb_get_mode(&m) == 0) {
		addr = (unsigned int)m.smem_start;
		width = m.width;
		height = m.height;
		pitch = m.pitch;
		bpp = m.bpp;
		klog_hex("nikel-disp: fb smem_start=", (unsigned int)m.smem_start);
		klog_hex("nikel-disp: fb smem_hi=",
			 (unsigned int)(m.smem_start >> 32));
		klog_hex("nikel-disp: fb smem_len=", m.smem_len);
		klog_hex("nikel-disp: fb line_length=", m.pitch);
		klog_hex("nikel-disp: fb xres=", m.width);
		klog_hex("nikel-disp: fb yres=", m.height);
		klog_hex("nikel-disp: fb bpp=", m.bpp);
		klog_hex("nikel-disp: fb xoffset=", m.xoffset);
		klog_hex("nikel-disp: fb yoffset=", m.yoffset);
	} else {
		klog("nikel-disp: fb0 ioctl failed, using 0x5e605000\n");
	}

	if (!M || !R) {
		klog_hex("nikel-disp: start map M=", (unsigned int)(unsigned long)M);
		klog_hex("nikel-disp: start map R=", (unsigned int)(unsigned long)R);
		return;
	}
	/*
	 * The p21 cmdline carries a hard-coded BOE lcm= on some units even when
	 * LK actually left a Tianma panel running.  LK leaves Tianma panels in
	 * burst video mode (3); BOE is in sync-pulse mode (1).  Use the DSI
	 * mode sampled before any forcing as a second detection source.
	 */
	if (D)
		lk_dsi_mode = D[DSI_MODE_CTRL / 4] & 0x3u;
	if (panel_kind == 0 && lk_dsi_mode == 3)
		panel_kind = 3;
	tianma = panel_kind != 0;

	if (panel_kind == 3)
		klog("nikel-disp: panel=tianma (nt35596 phantom, LK burst mode)\n");
	else if (panel_kind == 2)
		klog("nikel-disp: panel=tianma2 (nt35596 phantom_2)\n");
	else if (panel_kind == 1)
		klog("nikel-disp: panel=tianma (nt35596)\n");
	else
		klog("nikel-disp: panel=boe (nt35532)\n");
	klog_hex("nikel-disp: LK DSI mode=", (unsigned int)lk_dsi_mode);

	/* ddp_path.c:228-241: DSI0_SEL_IN=RDMA0, RDMA0_SOUT=DSI0. */
	M[0x07c / 4] = 2;
	M[0x090 / 4] = 2;
	M[0x098 / 4] = 1;

	/* Prefer the vendor 450 MHz mm_sel parent; if the clock framework
	 * cannot provide it, keep 325 MHz and scale the SODI watermark. */
	mmsys_rate = disp_set_mmsys_clock();
	mmsys_450 = (mmsys_rate >= 400000000u);
	klog_hex("nikel-disp: mmsys_450=", (unsigned int)mmsys_450);
	klog_hex("nikel-disp: mmsys_rate=", mmsys_rate);

	disp_rdma_program(R, addr, width, height, pitch, bpp, 1, mmsys_450);

	/* The shared-SRAM FIFO is a hypothesis.  Verify it actually advances
	 * at first stage (reads here are safe); otherwise fall back to the
	 * DRAM FIFO so the green diagnostic still displays. */
	{
		unsigned int line_a = R[RDMA_OUT_LINE_CNT / 4];
		unsigned int line_b;

		sleep_ms(100);
		line_b = R[RDMA_OUT_LINE_CNT / 4];
		if (line_a == line_b) {
			klog("nikel-disp: SRAM FIFO no progress; using 512 DRAM FIFO\n");
			disp_rdma_program(R, addr, width, height, pitch, bpp, 0,
					  mmsys_450);
		} else {
			klog("nikel-disp: SRAM FIFO advancing\n");
		}
	}

	if (D) {
		/* DSI0 is already live in SYNC_PULSE video mode; only mask
		 * the interrupts (no Linux handler) and clear VM_CMD_DONE. */
		D[DSI_INTEN / 4] = 0;
		D[DSI_INTSTA / 4] &= ~(1u << 5);
		if (!(D[DSI_START / 4] & 1u)) {
			unsigned int s = D[DSI_START / 4];
			D[DSI_START / 4] = s & ~1u;
			D[DSI_START / 4] = s | 1u;
		}
		/* LK brings Tianma panels up in BURST_VDO_MODE (3); keep
		 * that mode.  BOE is the only panel we normalize to
		 * SYNC_PULSE_VDO_MODE (1). */
		if (!tianma && (D[DSI_MODE_CTRL / 4] & 0x3u) != 1u)
			D[DSI_MODE_CTRL / 4] =
				(D[DSI_MODE_CTRL / 4] & ~0x3u) | 1u;
		if (!(D[DSI_PHY_LCCON / 4] & 1u))
			D[DSI_PHY_LCCON / 4] |= 1u;

		/* All supported panels use the vendor wake tail.  In
		 * particular the NT35596 phantom must NOT replay the 497-row
		 * init table or pulse GPIO180: LK has already initialized it,
		 * and replay leaves the panel dark on the phantom variant. */
		disp_dsi_vm_write(D, 0x11, 0);
		sleep_ms(120);
		disp_dsi_vm_write(D, 0x29, 0);
		sleep_ms(20);
		disp_dsi_vm_write(D, 0x51, 200);
	}
	klog("nikel-disp: RDMA0 -> DSI0 programmed (vendor GMC 0x00c400a8, SRAM FIFO 0x880000a8)\n");
}


static void fb_fill(unsigned int colour)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/fb0", O_RDWR, 0);
	long p;
	int i;

	if (fd < 0) {
		klog_hex("nikel-fb: fill open rc=", (unsigned int)fd);
		return;
	}
	p = sc6(SYS_mmap, 0, 1080 * 1920 * 4, PROT_RW, MAP_SHARED, fd, 0);
	if (p < 0) {
		klog_hex("nikel-fb: fill mmap rc=", (unsigned int)p);
		sc1(SYS_close, fd);
		return;
	}
	for (i = 0; i < 1080 * 1920; i++)
		((unsigned int *)p)[i] = colour;
	klog("nikel-fb: visible buffer filled (test colour)\n");
	sc1(SYS_close, fd);
}

static void fb_test(void)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/fb0", O_RDWR, 0);
	long p;
	int i;

	if (fd < 0) {
		klog_hex("nikel-fb: open rc=", (unsigned int)fd);
		return;
	}
	p = sc6(SYS_mmap, 0, 0x17bb000, PROT_RW, MAP_SHARED, fd, 0);
	if (p < 0) {
		klog_hex("nikel-fb: mmap rc=", (unsigned int)p);
		sc1(SYS_close, fd);
		return;
	}
	for (i = 0; i < 3 * 1080 * 1920; i++)
		((unsigned int *)p)[i] = 0xff000000;
	klog("nikel-fb: framebuffer cleared to black\n");
	sc1(SYS_close, fd);
}


/* ---------------------------------------------------------------------
 * Touch: FT5346 at i2c 0x38.
 *
 * The vendor pinctrl node drives three pins (from the vendor pin states):
 *   58  vtouch enable   (state_enable_regulator_output0/1, output-high)
 *   68  reset           (state_rst_output0/1, low then high)
 *   85  interrupt       (state_eint_as_int, EINT)
 *
 * The in-tree mt6797 pinctrl driver cannot be used on this device (its
 * probe fails, and enabling the pin states disturbs the boot), so the
 * pins are driven directly through the GPIO register window.  Touch is
 * polled, so no EIC port is needed.
 *
 * Register layout (drivers/pinctrl/mediatek/pinctrl-mt6797.c):
 *   mode = 0x300 + (pin/8)*0x10, 4 bits at (pin%8)*4
 *   dir  = 0x000 + (pin/32)*0x10, bit (pin%32)
 *   dout = 0x100 + (pin/32)*0x10, bit (pin%32)
 *   din  = 0x200 + (pin/32)*0x10, bit (pin%32)
 */
#define NIKEL_GPIO_BASE 0x10005000
#define I2C_RDWR	0x0707

struct nikel_i2c_msg {
	unsigned short addr;
	unsigned short flags;
	unsigned short len;
	unsigned char *buf;
};

struct nikel_i2c_rdwr {
	struct nikel_i2c_msg *msgs;
	unsigned int nmsgs;
};

/* One combined write-register/read-byte transfer through i2c-dev. */
static int i2c_read_reg(int bus, int addr, int reg, unsigned char *out)
{
	char path[16];
	unsigned char r = (unsigned char)reg;
	unsigned char v = 0;
	struct nikel_i2c_msg msgs[2];
	struct nikel_i2c_rdwr d;
	long fd, rc;

	path[0] = '/'; path[1] = 'd'; path[2] = 'e'; path[3] = 'v';
	path[4] = '/'; path[5] = 'i'; path[6] = '2'; path[7] = 'c';
	path[8] = '-'; path[9] = (char)('0' + (bus % 10)); path[10] = 0;

	fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_RDWR, 0);
	if (fd < 0)
		return (int)fd;

	msgs[0].addr = (unsigned short)addr;
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = &r;
	msgs[1].addr = (unsigned short)addr;
	msgs[1].flags = 1;
	msgs[1].len = 1;
	msgs[1].buf = &v;
	d.msgs = msgs;
	d.nmsgs = 2;

	rc = sc3(SYS_ioctl, fd, I2C_RDWR, (long)&d);
	sc1(SYS_close, fd);
	if (rc < 0)
		return (int)rc;
	*out = v;
	return 0;
}


/* Mux I2C pad candidates and probe a known address on each bus, so we
 * learn which of the SoC's pad groups is actually wired.  Failed
 * transfers NACK quickly now that auto_restart works. */
static void i2c_pair_scan(void)
{
	static const struct {
		const char *name;
		int bus;
		unsigned int scl, sda, func;
		int addr;
		int reg;
	} scan[] = {
		/* charger / PMIC companions: vendor i2c0 = Linux i2c-8 */
		{ "chg SCL0_0/SDA0_0", 8, 37, 38, 1, 0x6b, 0x00 },
		{ "chg SCL0_1/SDA0_1", 8, 51, 52, 4, 0x6b, 0x00 },
		{ "chg SCL0_2/SDA0_2", 8, 57, 60, 2, 0x6b, 0x00 },
		{ "chg SCL0_3/SDA0_3", 8, 92, 91, 5, 0x6b, 0x00 },
		/* sensors: vendor i2c1 = Linux i2c-6; pair C uses GPIO58
		 * which is the touch enable, so skip it */
		{ "sen SCL1_0/SDA1_0", 6, 55, 56, 1, 0x68, 0x00 },
		{ "sen SCL1_1/SDA1_1", 6, 53, 54, 4, 0x68, 0x00 },
		{ "sen SCL1_3/SDA1_3", 6, 111, 110, 2, 0x68, 0x00 },
	};
	int i;
	int chg_pair = -1, sen_pair = -1;

	for (i = 0; i < (int)(sizeof(scan) / sizeof(scan[0])); i++) {
		unsigned char v = 0;
		int rc;

		gpio_mode(scan[i].sda, scan[i].func);
		gpio_mode(scan[i].scl, scan[i].func);
		sleep_ms(5);
		rc = i2c_read_reg(scan[i].bus, scan[i].addr, scan[i].reg, &v);
		klog_hex(scan[i].name, (unsigned int)rc);
		if (rc == 0) {
			klog_hex("nikel-i2c: value=", v);
			if (scan[i].bus == 8 && chg_pair < 0)
				chg_pair = i;
			if (scan[i].bus == 6 && sen_pair < 0)
				sen_pair = i;
			continue;
		}
		/* leave a non-responding pair as a high-Z GPIO */
		gpio_mode(scan[i].sda, 0);
		gpio_mode(scan[i].scl, 0);
		gpio_dir(scan[i].sda, 0);
		gpio_dir(scan[i].scl, 0);
	}

	/* unmux every candidate that was not selected, including the
	 * alternate pairs that happened to ACK (same net or another load) */
	for (i = 0; i < (int)(sizeof(scan) / sizeof(scan[0])); i++) {
		if (i == chg_pair || i == sen_pair)
			continue;
		gpio_mode(scan[i].sda, 0);
		gpio_mode(scan[i].scl, 0);
		gpio_dir(scan[i].sda, 0);
		gpio_dir(scan[i].scl, 0);
	}

	/* keep the responding pairs muxed for adb i2cget/i2cdetect */
	if (chg_pair >= 0) {
		gpio_mode(scan[chg_pair].sda, scan[chg_pair].func);
		gpio_mode(scan[chg_pair].scl, scan[chg_pair].func);
		klog("nikel-i2c: charger pair selected\n");
	} else {
		klog("nikel-i2c: no charger pair responded\n");
	}
	if (sen_pair >= 0) {
		gpio_mode(scan[sen_pair].sda, scan[sen_pair].func);
		gpio_mode(scan[sen_pair].scl, scan[sen_pair].func);
		klog("nikel-i2c: sensor pair selected\n");
	} else {
		klog("nikel-i2c: no sensor pair responded\n");
	}
}


/* Candidate workaround: 6.6 nikel has CONFIG_MTK_SCPSYS off and the
 * mtk-pm-domains MT6797 table has no ISP domain, so nothing powers the ISP
 * block before camsys/SENINF register accesses.  Power it on directly with
 * the same SPM sequence as mtk-scpsys.c (MT6797 ISP: ctl 0x308, status
 * bit 5, SRAM PD bits 9:8 / ack 13:12, no bus protect). */
static void camera_isp_power_on(void)
{
	volatile unsigned int *s = map_phys(0x10006000UL);
	unsigned int v;
	int i;

	if (!s) {
		klog("NIKEL_CAMERA_TEST: SPM map failed\n");
		return;
	}
	if ((s[0x180 / 4] & (1u << 5)) && (s[0x184 / 4] & (1u << 5))) {
		klog("NIKEL_CAMERA_TEST: ISP domain already on\n");
		return;
	}
	v = s[0x308 / 4];
	v |= (1u << 2) | (1u << 3);	/* PWR_ON | PWR_ON_2ND */
	s[0x308 / 4] = v;
	for (i = 0; i < 200; i++) {
		if ((s[0x180 / 4] & (1u << 5)) &&
		    (s[0x184 / 4] & (1u << 5)))
			break;
		sleep_ms(1);
	}
	v = s[0x308 / 4];
	v &= ~(1u << 4);		/* PWR_CLK_DIS */
	v &= ~(1u << 1);		/* PWR_ISO */
	v |= (1u << 0);			/* PWR_RST_B */
	s[0x308 / 4] = v;
	v = s[0x308 / 4];
	v &= ~((1u << 9) | (1u << 8));	/* SRAM power down off */
	s[0x308 / 4] = v;
	for (i = 0; i < 200; i++) {
		if (!(s[0x308 / 4] & ((1u << 13) | (1u << 12))))
			break;
		sleep_ms(1);
	}
	klog_hex("NIKEL_CAMERA_TEST: ISP_PWR_CON=", s[0x308 / 4]);
	klog_hex("NIKEL_CAMERA_TEST: ISP_PWR_STATUS=", s[0x180 / 4]);
}

/* Power the touch up, release reset, then probe every i2c bus for the
 * FT5346.  The bus number is not stable, so scan 0..9. */
static void touch_power_on(void)
{
	int bus;

	/* Bring-up convenience: let the adb shell (uid 2000) use i2cdetect /
	 * i2cget to debug the touch and sensors. */
	for (bus = 0; bus < 10; bus++) {
		char p[16];

		p[0] = '/'; p[1] = 'd'; p[2] = 'e'; p[3] = 'v';
		p[4] = '/'; p[5] = 'i'; p[6] = '2'; p[7] = 'c';
		p[8] = '-'; p[9] = (char)('0' + bus); p[10] = 0;
		{
			long crc = sc4(SYS_fchmodat, AT_FDCWD, (long)p, 0666, 0);

			if (bus == 5)
				klog_hex("nikel-touch: chmod i2c5 rc=",
					 (unsigned int)crc);
		}
	}
	klog_hex("nikel-touch: chmod reset rc=",
		 (unsigned int)sc4(SYS_fchmodat, AT_FDCWD,
				   (long)"/dev/nikel_reset", 0666, 0));

	gpio = map_phys(NIKEL_GPIO_BASE);
	if (!gpio) {
		klog("nikel-touch: gpio map failed\n");
		return;
	}

	/* I2C4 pads must be muxed by hand: the in-tree pinctrl driver does
	 * not probe, and the vendor pin states are not applied.  MT6797 has
	 * three possible I2C4 pad pairs; the vendor muxes all of them:
	 *   238/239  SDA4_0/SCL4_0  func 1
	 *   234/235  SCL4_1/SDA4_1  func 3
	 *   242/243  SCL4_2/SDA4_2  func 3 */
	gpio_mode(238, 1);
	gpio_mode(239, 1);
	klog_hex("nikel-touch: gpio mode238=", *gpioreg(0x4d0));

	/* vtouch enable (GPIO58) high */
	gpio_mode(58, 0);
	gpio_dir(58, 1);
	gpio_set(58, 1);
	sleep_ms(20);

	/* reset (GPIO68): low pulse, then release high */
	gpio_mode(68, 0);
	gpio_dir(68, 1);
	gpio_set(68, 0);
	sleep_ms(20);
	gpio_set(68, 1);
	sleep_ms(400);

	/* interrupt (GPIO85) as plain input; touch is polled */
	gpio_mode(85, 0);
	gpio_dir(85, 0);

	klog_hex("nikel-touch: gpio mode58=", *gpioreg(0x370));
	klog_hex("nikel-touch: gpio mode68=", *gpioreg(0x380));
	klog_hex("nikel-touch: gpio mode85=", *gpioreg(0x3a0));
	klog_hex("nikel-touch: gpio dirb1=", *gpioreg(0x010));
	klog_hex("nikel-touch: gpio dirb2=", *gpioreg(0x020));
	klog_hex("nikel-touch: gpio doutb1=", *gpioreg(0x110));
	klog_hex("nikel-touch: gpio doutb2=", *gpioreg(0x120));
	klog_hex("nikel-touch: gpio dinb2=", *gpioreg(0x220));
	klog_hex("nikel-touch: gpio int85=", gpio_get(85));

	/* Controller read test against a known value: the touch answered
	 * 0x54 over bit-bang, so a controller WRRD of 0xa3 must return it.
	 * The I2C4 pads are still muxed to the controller here; the polled
	 * module remuxes them to GPIO afterwards. */
	{
		unsigned char id = 0;
		int rc = i2c_read_reg(5, 0x38, 0xa3, &id);

		klog_hex("nikel-i2c: touch ctrl rc=", (unsigned int)rc);
		klog_hex("nikel-i2c: touch ctrl id=", id);
	}

	/* The DA9214 on vendor i2c6 (Linux i2c-2, GPIO151/152). */
	{
		unsigned char v = 0;
		int rc;

		gpio_mode(151, 1);
		gpio_mode(152, 1);
		rc = i2c_read_reg(2, 0x68, 0x50, &v);
		klog_hex("nikel-i2c: da9214 rc=", (unsigned int)rc);
		klog_hex("nikel-i2c: da9214 status_a=", v);
	}

	/* The polled bit-banged input driver probes all I2C4 pad pairs and
	 * reports the FT5x06 multi-touch packets. */
	{
		int mrc = load_module("/lib/modules/nikel_touch.ko");

		klog_hex("nikel-touch: module rc=", (unsigned int)-mrc);
	}

	i2c_pair_scan();

	/* Sensor/IIO drivers are modules so they probe after the pads are
	 * muxed (their i2c clients already exist from DT). */
	{
		static const char *mods[] = {
			"/lib/modules/bmi160_core.ko",
			"/lib/modules/bmi160_i2c.ko",
			"/lib/modules/bmp280.ko",
			"/lib/modules/bmp280-i2c.ko",
			"/lib/modules/yamaha-yas530.ko",
			"/lib/modules/cw2015_battery.ko",
			"/lib/modules/nikel_charger.ko",
			"/lib/modules/nikel_alsps.ko",
		};
		int m;

		for (m = 0; m < (int)(sizeof(mods) / sizeof(mods[0])); m++) {
			int mrc = load_module(mods[m]);

			klog_hex(mods[m], (unsigned int)-mrc);
		}
	}


	camera_isp_power_on();

	/* nikel camera test: mux the camera I2C pads and MCLK/control pins.
	 * The vendor pinctrl node in the production DT has no mainline
	 * reg-names, so do not depend on pinctrl having applied them. */
	{
		static const unsigned int i2c_pads[] = {
			95, 96,		/* SDA2_0 / SCL2_0 */
			74, 75,		/* SCL3_0 / SDA3_0 */
		};
		unsigned int p;

		for (p = 0; p < sizeof(i2c_pads) / sizeof(i2c_pads[0]); p++)
			gpio_mode(i2c_pads[p], 1);

		/* CMMCLK0/1, then reset/powerdown/flash-enable/AVDD-enable */
		gpio_mode(30, 1);
		gpio_mode(31, 1);
		gpio_mode(28, 0);
		gpio_mode(32, 0);
		gpio_mode(33, 0);
		gpio_mode(140, 0);
		gpio_mode(253, 0);
	}

	/* Camera modules: camsys clock provider first, then the flash/lens,
	 * the SENINF capture driver (it registers the sensor MCLKs and the
	 * async notifier), and finally the two sensors. */
	/* KernelSU must load as early as possible (manual_insmod / late-load
	 * mode still enforces SELinux, so first-stage pid-1 load is preferred).
	 * The kernel carries the ksu_exports shim, so all symbols resolve. */
	{
		int krc = load_module("/lib/modules/kernelsu.ko");

		klog_hex("/lib/modules/kernelsu.ko", (unsigned int)-krc);
	}

	klog("NIKEL_CAMERA_TEST: loading camera modules\n");
	{
		static const char *cammods[] = {
			"/lib/modules/led-class-flash.ko",
			"/lib/modules/clk-mt6797-cam.ko",
			"/lib/modules/leds-lm3643.ko",
			"/lib/modules/dw9719.ko",
			"/lib/modules/mt6797-seninf.ko",
			"/lib/modules/s5k3l8.ko",
			"/lib/modules/s5k5e8.ko",
		};
		int m;

		for (m = 0; m < (int)(sizeof(cammods) / sizeof(cammods[0])); m++) {
			int mrc = load_module(cammods[m]);

			klog_hex(cammods[m], (unsigned int)-mrc);
		}
	}
	klog("NIKEL_CAMERA_TEST: camera modules done\n");

	/* DEBUG A: the vendor MediaTek WMT/STP owner stack is present in the
	 * ramdisk but intentionally NOT loaded in the first stage.  Load it
	 * later from Android: sh /vendor/bin/nikel-connectivity-load.sh */
	klog("NIKEL_CONNECTIVITY_MODULES_NOT_LOADED_IN_FIRST_STAGE (manual load from Android)\n");

	/* Keys, button backlight, flashlight and vibrator.  The PMIC and
	 * i2c controllers are up by now, so these probe immediately. */
	{
		static const char *hwmods[] = {
			"/lib/modules/nikel_keypad.ko",
			"/lib/modules/nikel_pwrkey.ko",
			"/lib/modules/nikel_leds.ko",
			"/lib/modules/nikel_flashlight.ko",
			"/lib/modules/nikel_vibrator.ko",
		};
		int m;

		for (m = 0; m < (int)(sizeof(hwmods) / sizeof(hwmods[0])); m++) {
			int mrc = load_module(hwmods[m]);

			klog_hex(hwmods[m], (unsigned int)-mrc);
		}
	}

	/* Panfrost and its DRM/scheduler helpers, after the GPU clock tree. */
	{
		static const char *gpumods[] = {
			"/lib/modules/fan53555.ko",
			/* RT5735 @0x1c: the GPU buck on units without FAN53555.
			 * Loading it before panfrost lets the "mali-alt" supply
			 * resolve on those boards instead of deferring forever. */
			"/lib/modules/rt5735-regulator.ko",
			"/lib/modules/drm.ko",
			"/lib/modules/gpu-sched.ko",
			"/lib/modules/drm_shmem_helper.ko",
			"/lib/modules/clk-mt6797-mfg.ko",
			"/lib/modules/panfrost.ko",
		};
		int m;

		for (m = 0; m < (int)(sizeof(gpumods) / sizeof(gpumods[0])); m++) {
			int mrc = load_module(gpumods[m]);

			klog_hex(gpumods[m], (unsigned int)-mrc);
		}

		/*
		 * The first Panfrost probe can return -22 before the GPU clock /
		 * regulator providers are fully ready.  A module reload is enough
		 * to retry the platform probe; do it a bounded number of times and
		 * leave /dev/dri/renderD128 established for the GSI.
		 */
		{
			static const char *render = "/dev/dri/renderD128";
			int attempt;

			wait_path(render, 2000);
			for (attempt = 1; attempt <= 4 && !have(render); attempt++) {
				klog_hex("nikel-gpu: panfrost retry=", attempt);
				sc2(SYS_delete_module, (long)"panfrost", 0);
				sleep_ms(200);
				if (load_module("/lib/modules/panfrost.ko") != 0)
					klog("nikel-gpu: panfrost reload failed\n");
				wait_path(render, 2000);
			}
			klog_hex("nikel-gpu: renderD128=", have(render));
		}
	}
}

void _start(void)
{
	long fd;
	int i;

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/proc", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/sys", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/cache", 0755);
	sc5(SYS_mount, (long)"proc", (long)"/proc", (long)"proc", 0, 0);
	/* Keep apexd-bootstrap's early output visible: the default
	 * ratelimit suppresses ~130 lines at exactly the wrong moment. */
	write_file("/proc/sys/kernel/printk_ratelimit_burst", "100000");
	write_file("/proc/sys/kernel/printk_ratelimit", "1");
	write_file("/proc/sys/kernel/printk_devkmsg", "on");
	write_file("/proc/sys/kernel/printk", "7 4 1 7");
	sc5(SYS_mount, (long)"sysfs", (long)"/sys", (long)"sysfs", 0, 0);
	sc5(SYS_mount, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev/__properties__", 0755);
	{
		long pr = sc5(SYS_mount, (long)"tmpfs", (long)"/dev/__properties__",
			      (long)"tmpfs", 0, (long)"mode=0755");
		klog_hex("nikel-init: properties tmpfs rc=", (unsigned int)pr);
	}

	/* Stop mtk-wdt *before* the long eMMC polls: with the old order the
	 * two waits alone (12 s + 30 s) exceeded the 31 s watchdog timeout. */
	watchdog_disable();

	/* A wedged probe must not escalate to hung_task_panic while we still
	 * have a usable console/log path. */
	write_str("/proc/sys/kernel/hung_task_panic", "0");

	klog("nikel-init: USERSPACE_REACHED kernel=6.6\n");
	klog("nikel-init: p30 2026-12-20 apex-relabel+tianma\n");
	boot_failsafe_arm(180000);

	/* eMMC: bounded wait, then force a fresh host probe if the single
	 * non-removable scan failed (see mmc_wait_rescan()). */
	mmc_wait_rescan();

	/* From here on Android owns the eMMC; no host rebind is allowed. */
	android_handoff = 1;

	if (have("/dev/mmcblk0"))
		klog("nikel-init: mmcblk0 present\n");
	else
		klog("nikel-init: mmcblk0 MISSING after retries\n");

	if (have("/dev/mmcblk0")) {
		/* partition scan needs block reads at the initial clock */
		for (i = 0; i < 24; i++) {
			if (have("/dev/mmcblk0p28"))
				break;
			sleep_ms(500);
		}
	}

	if (have("/dev/mmcblk0p28"))
		klog("nikel-init: mmcblk0p28 present\n");
	else
		klog("nikel-init: mmcblk0p28 MISSING\n");

	if (have("/dev/fb0"))
	{
		int mrc;

		klog("nikel-init: fb0 present\n");
		fb_test();
		disp_start();
		/* Solid green so a working scan-out is unmistakable;
		 * Android overwrites fb0 once userspace paints. */
		fb_fill(0xff00ff00);
		disp_regs_dump();
		disp_log_clocks();
		/* Backlight touches only DSI0 + GPIO50.  Load it while the
		 * display block is known live, before A72/PMIC/camera init
		 * can disturb shared clock/power state: a probe seconds
		 * later has been observed to hang on a DSI register read. */
		mrc = load_module("/lib/modules/nikel_backlight.ko");
		klog_hex("/lib/modules/nikel_backlight.ko",
			 (unsigned int)-mrc);
	} else
		klog("nikel-init: fb0 MISSING\n");

	cpu_status();

	/* bring the two A72s online first, so the persistent log shows 0-9 */
	a72_experiment();

	/* Late fallback; normally a no-op because watchdog_disable() ran
	 * before the eMMC wait. */
	watchdog_disable();

	/* bring up modules/USB console, then hand off to the GSI if present */
	usb_stage();

	/* Touch needs the PMIC vldo28 rail that usb_stage() brings up, so
	 * power/reset it and load the polled input driver only now. */
	touch_power_on();

	boot_failsafe_cancel();
	dev_links();
	dev_dm();
	console_handoff();
	if (gsi_boot() < 0) {
		klog("nikel-init: GSI handoff unavailable, staying in console mode\n");
		logger_run(~0UL);
	}

	/* verify the full 10-CPU configuration still holds */
	log_online("nikel-init: online final = ");
	klog("nikel-init: reset via /dev/nikel_reset\n");
	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/nikel_reset", O_WRONLY, 0);
	if (fd >= 0) {
		sc3(SYS_write, fd, (long)"1", 1);
		sc1(SYS_close, fd);
	}

	for (;;)
		sleep_ms(30000);
}
