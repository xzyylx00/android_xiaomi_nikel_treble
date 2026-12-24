/*
 * nikel framebuffer diagnostic, userspace half.
 *
 * If /dev/fb0 exists, paint it opaque green so the panel shows:
 *   green -> simplefb works
 *   red   -> only the kernel-side paint worked (/dev/fb0 missing)
 *   logo  -> framebuffer base is wrong
 * Always records the outcome in pstore pmsg and the kernel log.
 */

typedef long s64;

#define AT_FDCWD        (-100)
#define O_RDONLY        0
#define O_WRONLY        1
#define O_RDWR          2

#define SYS_read        63
#define SYS_write       64
#define SYS_openat      56
#define SYS_close       57
#define SYS_mkdirat     34
#define SYS_mount       40
#define SYS_nanosleep   101
#define SYS_mmap        222

#define PROT_READ       1
#define PROT_WRITE      2
#define MAP_SHARED      1

#define FB_LEN          0x7f8000UL
#define FB_TOP_LEN      (4352UL * 240UL)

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

static int slen(const char *s)
{
	int n = 0;
	while (s[n])
		n++;
	return n;
}

static void log_both(const char *s)
{
	long fd;

	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY, 0);
	if (fd >= 0) {
		sc3(SYS_write, fd, (long)s, slen(s));
		sc1(SYS_close, fd);
	}
	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/pmsg0", O_WRONLY, 0);
	if (fd >= 0) {
		sc3(SYS_write, fd, (long)s, slen(s));
		sc1(SYS_close, fd);
	}
}

static void sleep_ms(unsigned long ms)
{
	long ts[2];

	ts[0] = ms / 1000;
	ts[1] = (ms % 1000) * 1000000L;
	sc2(SYS_nanosleep, (long)ts, 0);
}

void _start(void)
{
	long fd;
	unsigned int *p;
	unsigned long i;

	sc3(SYS_mkdirat, AT_FDCWD, (long)"/dev", 0755);
	sc5(SYS_mount, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);

	log_both("nikel-fb: userspace start\n");

	fd = sc4(SYS_openat, AT_FDCWD, (long)"/dev/fb0", O_RDWR, 0);
	if (fd < 0) {
		log_both("nikel-fb: /dev/fb0 MISSING\n");
	} else {
		p = (unsigned int *)sc6(SYS_mmap, 0, FB_LEN,
					PROT_READ | PROT_WRITE, MAP_SHARED,
					fd, 0);
		if ((long)p < 0) {
			log_both("nikel-fb: mmap FAILED\n");
		} else {
			for (i = 0; i < FB_TOP_LEN / 4; i++)
				p[i] = 0xff00ff00;	/* opaque green top strip */
			log_both("nikel-fb: painted green /dev/fb0 OK\n");
		}
		sc1(SYS_close, fd);
	}

	for (;;)
		sleep_ms(30000);
}
