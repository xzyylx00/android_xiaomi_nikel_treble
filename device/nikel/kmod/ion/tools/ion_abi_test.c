/*
 * ion_abi_test.c - freestanding aarch64 ABI smoke test for nikel_ion.
 *
 * Talks to /dev/ion with the exact 3.18 ioctl numbers and structure layouts
 * that the stock 32/64-bit libion/libion_mtk use, without linking against
 * bionic or any Android library.  Build (host):
 *
 *   $CC --target=aarch64-linux-android -O2 -static -nostdlib -fno-pie -no-pie \
 *       -fno-stack-protector -Wl,-e,_start -o ion_abi_test ion_abi_test.c
 *
 * Push to /data/local/tmp and run as root.  Exit code 0 = all checks passed.
 * Every failure prints a single line; see docs/ION-HW-2026-12-13.md.
 */
typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long u64;
typedef long s64;

#define SYS_write 64
#define SYS_openat 56
#define SYS_close 57
#define SYS_ioctl 29
#define SYS_mmap 222
#define SYS_exit_group 94

#define AT_FDCWD (-100)
#define O_RDWR 2
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1

/* arm64 struct layouts of the 3.18 uapi (see ion_uapi.h) */
struct ion_allocation_data {
	u64 len;
	u64 align;
	u32 heap_id_mask;
	u32 flags;
	int handle;
	u32 pad;
};

struct ion_fd_data {
	int handle;
	int fd;
};

struct ion_handle_data {
	int handle;
};

struct ion_custom_data {
	u32 cmd;
	u32 pad;
	u64 arg;
};

struct ion_sys_data_k {
	u32 sys_cmd;
	u32 pad;
	union {
		struct {
			union {
				int handle;
				void *kernel_handle;
			} h;
			void *va;
			u32 size;
			u32 sync_type;
		} cache;
		struct {
			union {
				int handle;
				void *kernel_handle;
			} h;
			u32 phy_addr;
			u32 pad2;
			u64 len;
		} phys;
		struct {
			char name[16];
		} name;
		u8 raw[192];
	} u;
};

#define ION_IOC_ALLOC 0xC0204900UL
#define ION_IOC_FREE 0xC0044901UL
#define ION_IOC_MAP 0xC0084902UL
#define ION_IOC_SHARE 0xC0084904UL
#define ION_IOC_IMPORT 0xC0084905UL
#define ION_IOC_CUSTOM 0xC0104906UL

#define ION_CMD_SYSTEM 0
#define ION_SYS_GET_PHYS 1
#define ION_SYS_SET_CLIENT_NAME 4

#define ION_HEAP_SYSTEM_MASK (1U << 0)
#define ION_HEAP_SYSTEM_CONTIG_MASK (1U << 1)
#define ION_HEAP_MULTIMEDIA_MASK (1U << 10)
#define ION_HEAP_MULTIMEDIA_FOR_CAMERA_MASK (1U << 12)
#define ION_HEAP_FB_MASK (1U << 11)
#define ION_FLAG_CACHED 1U

static long syscall6(long n, long a, long b, long c, long d, long e, long f)
{
	register long x0 asm("x0") = a;
	register long x1 asm("x1") = b;
	register long x2 asm("x2") = c;
	register long x3 asm("x3") = d;
	register long x4 asm("x4") = e;
	register long x5 asm("x5") = f;
	register long x8 asm("x8") = n;

	asm volatile("svc #0"
		     : "+r"(x0)
		     : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8)
		     : "memory");
	return x0;
}

static long sys_write(int fd, const void *buf, u64 len)
{
	return syscall6(SYS_write, fd, (long)buf, len, 0, 0, 0);
}

static void print(const char *s)
{
	u64 n = 0;

	while (s[n])
		n++;
	sys_write(1, s, n);
}

static void print_hex(u64 v)
{
	char b[19];
	int i;

	b[0] = '0';
	b[1] = 'x';
	for (i = 0; i < 16; i++)
		b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 0xf];
	b[18] = '\0';
	print(b);
}

static void fail(const char *what, long v)
{
	print("FAIL ");
	print(what);
	print(" = ");
	print_hex((u64)v);
	print("\n");
	syscall6(SYS_exit_group, 1, 0, 0, 0, 0, 0);
}

static void ok(const char *what)
{
	print("ok   ");
	print(what);
	print("\n");
}

static int ion_open(void)
{
	long fd = syscall6(SYS_openat, AT_FDCWD, (long)"/dev/ion", O_RDWR, 0, 0, 0);

	if (fd < 0)
		fail("open /dev/ion", fd);
	return (int)fd;
}

static int alloc_handle(int fd, u32 mask, u64 len, u32 flags)
{
	struct ion_allocation_data d;
	long r;

	d.len = len;
	d.align = 0;
	d.heap_id_mask = mask;
	d.flags = flags;
	d.handle = -1;
	d.pad = 0;

	r = syscall6(SYS_ioctl, fd, ION_IOC_ALLOC, (long)&d, 0, 0, 0);
	if (r < 0)
		return (int)r;
	return d.handle;
}

static int map_fd(int fd, int handle)
{
	struct ion_fd_data d;
	long r;

	d.handle = handle;
	d.fd = -1;
	r = syscall6(SYS_ioctl, fd, ION_IOC_MAP, (long)&d, 0, 0, 0);
	if (r < 0)
		return (int)r;
	return d.fd;
}

static int share_fd(int fd, int handle)
{
	struct ion_fd_data d;
	long r;

	d.handle = handle;
	d.fd = -1;
	r = syscall6(SYS_ioctl, fd, ION_IOC_SHARE, (long)&d, 0, 0, 0);
	if (r < 0)
		return (int)r;
	return d.fd;
}

static int import_fd(int fd, int dmabuf_fd)
{
	struct ion_fd_data d;
	long r;

	d.handle = -1;
	d.fd = dmabuf_fd;
	r = syscall6(SYS_ioctl, fd, ION_IOC_IMPORT, (long)&d, 0, 0, 0);
	if (r < 0)
		return (int)r;
	return d.handle;
}

static int ion_free(int fd, int handle)
{
	struct ion_handle_data d;
	long r;

	d.handle = handle;
	r = syscall6(SYS_ioctl, fd, ION_IOC_FREE, (long)&d, 0, 0, 0);
	return (int)r;
}

static int custom(int fd, struct ion_sys_data_k *d)
{
	struct ion_custom_data c;
	long r;

	c.cmd = ION_CMD_SYSTEM;
	c.pad = 0;
	c.arg = (u64)d;
	r = syscall6(SYS_ioctl, fd, ION_IOC_CUSTOM, (long)&c, 0, 0, 0);
	return (int)r;
}

static void *do_mmap(int fd, u64 len)
{
	long p = syscall6(SYS_mmap, 0, (long)len, PROT_READ | PROT_WRITE,
			  MAP_SHARED, fd, 0);

	if (p < 0 && p > -4096)
		return (void *)0;
	return (void *)p;
}

/* Allocate, map, share, import, write/verify one buffer from @mask. */
static void test_heap(int fd, const char *name, u32 mask, u32 flags)
{
	const u64 len = 64 * 1024;
	int h, mfd, sfd, h2, i;
	volatile u8 *p;

	h = alloc_handle(fd, mask, len, flags);
	if (h < 0)
		fail(name, h);
	ok(name);

	mfd = map_fd(fd, h);
	if (mfd < 0)
		fail("ION_IOC_MAP", mfd);

	p = do_mmap(mfd, len);
	if (!p)
		fail("mmap", -1);

	for (i = 0; i < 4096; i++)
		p[i * 7 % len] = (u8)(i + mask);
	for (i = 0; i < 4096; i++)
		if (p[i * 7 % len] != (u8)(i + mask))
			fail("cpu readback", i);

	sfd = share_fd(fd, h);
	if (sfd < 0)
		fail("ION_IOC_SHARE", sfd);

	h2 = import_fd(fd, sfd);
	if (h2 < 0)
		fail("ION_IOC_IMPORT", h2);

	if (ion_free(fd, h2) < 0)
		fail("free imported", h2);
	if (ion_free(fd, h) < 0)
		fail("free", h);

	syscall6(SYS_close, sfd, 0, 0, 0, 0, 0);
	syscall6(SYS_close, mfd, 0, 0, 0, 0, 0);
	ok("alloc/mmap/share/import/free");
}

static void test_custom(int fd)
{
	static struct ion_sys_data_k d;
	int h, r;

	/* ION_SYS_SET_CLIENT_NAME */
	d.sys_cmd = ION_SYS_SET_CLIENT_NAME;
	for (r = 0; r < 16; r++)
		d.u.name.name[r] = 0;
	d.u.name.name[0] = 'n';
	d.u.name.name[1] = 'k';
	r = custom(fd, &d);
	if (r < 0)
		fail("ION_SYS_SET_CLIENT_NAME", r);
	ok("ION_SYS_SET_CLIENT_NAME");

	/* ION_SYS_GET_PHYS on the multimedia heap */
	h = alloc_handle(fd, ION_HEAP_MULTIMEDIA_MASK, 4096, 0);
	if (h < 0)
		fail("alloc mm for GET_PHYS", h);

	d.sys_cmd = ION_SYS_GET_PHYS;
	d.u.phys.h.handle = h;
	d.u.phys.phy_addr = 0;
	d.u.phys.len = 0;
	r = custom(fd, &d);
	if (r < 0) {
		print("note ION_SYS_GET_PHYS unsupported (no M4U): ");
		print_hex((u64)r);
		print("\n");
	} else {
		print("ok   ION_SYS_GET_PHYS phy=");
		print_hex(d.u.phys.phy_addr);
		print(" len=");
		print_hex(d.u.phys.len);
		print("\n");
	}
	ion_free(fd, h);
}

void _start(void)
{
	int fd = ion_open();

	ok("open /dev/ion");

	test_heap(fd, "system heap (mask 0x1)", ION_HEAP_SYSTEM_MASK, 0);
	test_heap(fd, "system heap cached (mask 0x1|ION_FLAG_CACHED)",
		  ION_HEAP_SYSTEM_MASK, ION_FLAG_CACHED);
	test_heap(fd, "system contig (mask 0x2)", ION_HEAP_SYSTEM_CONTIG_MASK, 0);
	test_heap(fd, "mm heap (mask 0x400)", ION_HEAP_MULTIMEDIA_MASK, 0);
	test_heap(fd, "camera heap (mask 0x1000)",
		  ION_HEAP_MULTIMEDIA_FOR_CAMERA_MASK, 0);
	test_heap(fd, "fb heap id 11 (mask 0x800, GRALLOC_USAGE_HW_FB)",
		  ION_HEAP_FB_MASK, 0);

	test_custom(fd);

	print("PASS\n");
	syscall6(SYS_exit_group, 0, 0, 0, 0, 0, 0);
}
