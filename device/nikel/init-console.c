/*
 * nikel 6.6 first-stage console init.
 *
 * Freestanding (no libc).  Mounts proc/sys/dev, then replays the interesting
 * part of the kernel log to /dev/console so it is visible on the panel via
 * fbcon.  Also replays the previous boot's pstore/ramoops log, if present.
 * Sleeps forever afterwards so the screen keeps the text.
 */

typedef unsigned long u64;
typedef long s64;

#define AT_FDCWD        (-100)
#define O_RDONLY        0
#define O_WRONLY        1
#define O_RDWR          2
#define O_NONBLOCK      04000

#define SYS_read        63
#define SYS_write       64
#define SYS_openat      56
#define SYS_close       57
#define SYS_mkdirat     34
#define SYS_mount       40
#define SYS_nanosleep   101
#define SYS_lseek       62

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

static int slen(const char *s)
{
	int n = 0;
	while (s[n])
		n++;
	return n;
}

static void puts_fd(long fd, const char *s)
{
	if (fd >= 0)
		sc3(SYS_write, fd, (long)s, slen(s));
}

static void putn_fd(long fd, const char *s, int n)
{
	if (fd >= 0 && n > 0)
		sc3(SYS_write, fd, (long)s, n);
}

static void mount_fs(const char *src, const char *tgt, const char *type)
{
	sc5(SYS_mount, (long)src, (long)tgt, (long)type, 0, 0);
}

static void sleep_ms(unsigned long ms)
{
	long ts[2];

	ts[0] = ms / 1000;
	ts[1] = (ms % 1000) * 1000000L;
	sc2(SYS_nanosleep, (long)ts, 0);
}

static int contains(const char *hay, int hlen, const char *needle)
{
	int nlen = slen(needle);
	int i;

	if (nlen == 0 || hlen < nlen)
		return 0;
	for (i = 0; i + nlen <= hlen; i++) {
		int j;

		for (j = 0; j < nlen; j++)
			if (hay[i + j] != needle[j])
				break;
		if (j == nlen)
			return 1;
	}
	return 0;
}

/* Interesting lines that should stay on the panel. */
static int interesting(const char *s, int n)
{
	return contains(s, n, "msdc") || contains(s, n, "mmc") ||
	       contains(s, n, "mtk-sd") || contains(s, n, "simplefb") ||
	       contains(s, n, "fb0") || contains(s, n, "Console") ||
	       contains(s, n, "console") || contains(s, n, "ramoops") ||
	       contains(s, n, "pstore") || contains(s, n, "ERROR") ||
	       contains(s, n, "error") || contains(s, n, "Call trace") ||
	       contains(s, n, "Unable") || contains(s, n, "deferred") ||
	       contains(s, n, "nikel-gki");
}

static char logbuf[131072];

/*
 * Read a text log from fd into logbuf (bounded), then print interesting
 * lines and the final 30 lines to the console.
 */
static void replay(long fd, const char *title)
{
	long console = sc4(SYS_openat, AT_FDCWD, (long)"/dev/console", O_WRONLY, 0);
	long total = 0;
	long n;

	if (fd < 0) {
		puts_fd(console, "nikel-gki: no log source: ");
		puts_fd(console, title);
		puts_fd(console, "\n");
		sc1(SYS_close, console);
		return;
	}

	while (total < (long)sizeof(logbuf)) {
		n = sc3(SYS_read, fd, (long)(logbuf + total),
			sizeof(logbuf) - total);
		if (n <= 0)
			break;
		total += n;
	}
	sc1(SYS_close, fd);

	puts_fd(console, "\n===== ");
	puts_fd(console, title);
	puts_fd(console, " =====\n");

	/* Interesting lines. */
	{
		long i = 0;

		while (i < total) {
			long e = i;

			while (e < total && logbuf[e] != '\n')
				e++;
			if (interesting(logbuf + i, e - i))
				putn_fd(console, logbuf + i, e - i + 1);
			i = e + 1;
		}
	}

	/* Tail. */
	puts_fd(console, "----- tail -----\n");
	{
		long i = total;
		int lines = 0;

		while (i > 0 && lines < 30) {
			i--;
			if (logbuf[i] == '\n' && i < total - 1)
				lines++;
		}
		if (i > 0)
			i++;
		putn_fd(console, logbuf + i, total - i);
	}
	sc1(SYS_close, console);
}

void _start(void)
{
	long console;
	long fd;
	long pstore;

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/proc", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/sys", 0755);
	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev", 0755);
	mount_fs("proc", "/proc", "proc");
	mount_fs("sysfs", "/sys", "sysfs");
	mount_fs("devtmpfs", "/dev", "devtmpfs");

	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg",
		 O_RDONLY | O_NONBLOCK, 0);
	/* Replaying the live ring into the console would interleave with the
	 * console itself; keep it for the pstore copy only. */
	if (fd >= 0)
		sc1(SYS_close, fd);

	pstore = sc4(SYS_openat, AT_FDCWD,
		     (long)"/sys/fs/pstore/console-ramoops-0", O_RDONLY, 0);
	if (pstore < 0)
		pstore = sc4(SYS_openat, AT_FDCWD,
			     (long)"/sys/fs/pstore/dmesg-ramoops-0",
			     O_RDONLY, 0);
	if (pstore >= 0)
		replay(pstore, "PREVIOUS BOOT pstore");

	console = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY, 0);
	puts_fd(console, "nikel-gki: FIRST_STAGE_OK kernel=6.6.144 console-init\n");
	sc1(SYS_close, console);

	console = sc4(SYS_openat, AT_FDCWD, (long)"/dev/console", O_WRONLY, 0);
	puts_fd(console, "\nnikel-gki: userspace reached, fbcon log above\n");
	sc1(SYS_close, console);

	for (;;)
		sleep_ms(30000);
}
