/*
 * Tiny freestanding first-stage init for nikel / GKI 6.6.
 * No libc, no dynamic loader.  It proves that the kernel reached userspace
 * and leaves a marker in pstore/pmsg plus a solid pattern on /dev/fb0.
 */

typedef unsigned long u64;
typedef long s64;

#define AT_FDCWD        (-100)
#define O_RDONLY        0
#define O_WRONLY        1
#define O_RDWR          2
#define O_CREAT         0100
#define O_TRUNC         01000
#define O_CLOEXEC       02000000

#define PROT_READ       1
#define PROT_WRITE      2
#define MAP_SHARED      1

#define SYS_write       64
#define SYS_openat      56
#define SYS_close       57
#define SYS_mkdirat     34
#define SYS_mount       40
#define SYS_nanosleep   101
#define SYS_mmap        222
#define SYS_exit        93
#define SYS_sync        81
#define SYS_lseek       62
#define SYS_reboot      142
#ifndef AUTO_REBOOT_SECS
#define AUTO_REBOOT_SECS 0
#endif
#ifndef AUTO_PANIC
#define AUTO_PANIC 0
#endif
#ifndef AUTO_PANIC_SECS
#define AUTO_PANIC_SECS 0
#endif

static inline s64 sc0(long n)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0");
	__asm__ volatile("svc #0" : "=r"(x0) : "r"(x8) : "memory");
	return x0;
}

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

static unsigned long slen(const char *s)
{
	unsigned long n = 0;
	while (s[n])
		n++;
	return n;
}

static void puts_fd(long fd, const char *s)
{
	if (fd >= 0)
		sc3(SYS_write, fd, (long)s, slen(s));
}

static void write_file(const char *path, const char *s)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd >= 0) {
		puts_fd(fd, s);
		sc1(SYS_close, fd);
	}
}

static void write_pmsg(const char *s)
{
	long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/pmsg0", O_WRONLY, 0);
	if (fd >= 0) {
		puts_fd(fd, s);
		sc1(SYS_close, fd);
	}
}

static void mount_fs(const char *src, const char *tgt, const char *type)
{
	sc5(SYS_mount, (long)src, (long)tgt, (long)type, 0, 0);
}

static int fill_fb(unsigned int color)
{
	static unsigned int *p;
	static unsigned long len = 1080UL * 1920UL * 4UL;
	unsigned long i;

	if (!p) {
		long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/fb0", O_RDWR | O_CLOEXEC, 0);

		if (fd < 0)
			return 0;

		p = (unsigned int *)sc6(SYS_mmap, 0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		sc1(SYS_close, fd);
		if ((long)p < 0) {
			p = 0;
			return 0;
		}
	}

	for (i = 0; i < len / 4; i++)
		p[i] = color;
	return 1;
}

static int write_log(const char *marker)
{
	long fd;
	long ret;
	int ok = 0;

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/mnt", 0755);
	sc5(SYS_mount, (long)"/dev/mmcblk0p28", (long)"/mnt", (long)"ext4", 0, 0);

	fd = sc4(SYS_openat, AT_FDCWD, (long)"/mnt/nikel.log",
		 O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd >= 0) {
		puts_fd(fd, "nikel-gki: FIRST_STAGE_OK via /cache/nikel.log\n");
		puts_fd(fd, marker);
		sc1(SYS_close, fd);
		ok = 1;
	}

	/* raw fallback into the expendable expdb tail, in case ext4/mount fails */
	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/mmcblk0p3", O_WRONLY, 0);
	if (fd >= 0) {
		ret = sc3(SYS_lseek, fd, 0x9ff000, 0);
		if (ret >= 0) {
			puts_fd(fd, "nikel-gki: FIRST_STAGE_OK via expdb raw\n");
			puts_fd(fd, marker);
		}
		sc1(SYS_close, fd);
	}
	sc0(SYS_sync);
	return ok;
}

static void sleep_ms(unsigned long ms)
{
	/* struct timespec { long tv_sec; long tv_nsec; } */
	long ts[2];
	ts[0] = ms / 1000;
	ts[1] = (ms % 1000) * 1000000L;
	sc2(SYS_nanosleep, (long)ts, 0);
}

void _start(void)
{
	static const char banner[] =
		"nikel-gki: 6.6 first-stage init reached userspace\n";
	static const char marker[] =
		"nikel-gki: FIRST_STAGE_OK kernel=6.6.144 initramfs=1\n";
	long kmsg;
	unsigned int colors[4] = { 0x00ff0000, 0x0000ff00, 0x000000ff, 0x00ffffff };

	puts_fd(1, banner);

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/proc", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/sys", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev", 0755);
	mount_fs("proc", "/proc", "proc");
	mount_fs("sysfs", "/sys", "sysfs");
	mount_fs("devtmpfs", "/dev", "devtmpfs");

	kmsg = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY, 0);
	puts_fd(kmsg, marker);
	puts_fd(1, marker);
	write_pmsg(marker);
	write_file("/boot-marker", marker);
	if (write_log(marker))
		sleep_ms(5000);
	else
		sleep_ms(25000);

	{
		long fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/nikel_reset", O_WRONLY, 0);
		if (fd >= 0) {
			puts_fd(fd, "1");
			sc1(SYS_close, fd);
		}
	}


	if (fill_fb(colors[0])) {
		puts_fd(kmsg, "nikel-gki: FB_FILL_OK\n");
		write_pmsg("nikel-gki: FB_FILL_OK\n");
	} else {
		puts_fd(kmsg, "nikel-gki: FB_FILL_FAIL\n");
		write_pmsg("nikel-gki: FB_FILL_FAIL\n");
	}

	if (AUTO_PANIC) {
		puts_fd(kmsg, "nikel-gki: AUTO_PANIC\n");
		write_pmsg("nikel-gki: AUTO_PANIC\n");
		sc1(SYS_exit, 0);
	}

	if (AUTO_PANIC_SECS) {
		int n = AUTO_PANIC_SECS / 2;
		int j;

		for (j = 0; j < n; j++) {
			fill_fb(colors[j & 3]);
			puts_fd(kmsg, marker);
			write_pmsg(marker);
			sleep_ms(2000);
		}
		puts_fd(kmsg, "nikel-gki: AUTO_PANIC_AFTER\n");
		write_pmsg("nikel-gki: AUTO_PANIC_AFTER\n");
		sc1(SYS_exit, 0);
	}

	if (AUTO_REBOOT_SECS) {
		int n = AUTO_REBOOT_SECS / 2;
		int j;

		for (j = 0; j < n; j++) {
			fill_fb(colors[j & 3]);
			puts_fd(kmsg, marker);
			write_pmsg(marker);
			sleep_ms(2000);
		}
		puts_fd(kmsg, "nikel-gki: AUTO_REBOOT\n");
		write_pmsg("nikel-gki: AUTO_REBOOT\n");
		sc4(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, 0);
	}

	for (;;) {
		int i;
		for (i = 0; i < 4; i++) {
			fill_fb(colors[i]);
			puts_fd(kmsg, marker);
			write_pmsg(marker);
			sleep_ms(2000);
		}
	}
}
