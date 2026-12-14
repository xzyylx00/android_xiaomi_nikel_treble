// SPDX-License-Identifier: GPL-2.0
/*
 * Benign M4U ABI smoke test for the 6.6 nikel codec-only port.
 *
 * Modes:
 *   (no args)          raw ioctl alloc/free on port 8 (VDEC_MC, LARB1)
 *   --port N           raw ioctl alloc/free on port N
 *   --config N         raw ioctl CONFIG_PORT for port N
 *                      (Virtuality=1, Security=0, Distance=1, Direction=0)
 *   --lib P [--port N] dlopen P (stock libm4u.so), call the mangled
 *                      MTKM4UDrv alloc/dealloc methods on a fake object
 *
 * Port numbers: 8 = M4U_PORT_HW_VDEC_MC_EXT (LARB1),
 *               32 = M4U_PORT_VENC_RCPU (LARB3).
 * The ioctl node is /dev/m4u; /proc/m4u is the read-only status file.
 * The alloc/free path only maps/unmaps a page table; it does not program a
 * LARB.  --config N is the test that writes SMI_LARB_MMU_EN, and the codec
 * build refuses it with -ENODEV unless the CCF clocks are present AND the SPM
 * power-status bit says the VDEC/VENC domain is already on.
 *
 * Build (arm64):
 *   $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang++ \
 *       -O2 -o m4u_abi_test m4u_abi_test.cpp -ldl
 * Build (32-bit):
 *   $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi34-clang++ \
 *       -O2 -o m4u_abi_test32 m4u_abi_test.cpp -ldl
 */

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

struct m4u_module {
	uint32_t port;
	unsigned long BufAddr;
	uint32_t BufSize;
	uint32_t prot;
	uint32_t MVAStart;
	uint32_t MVAEnd;
	uint32_t flags;
};

struct m4u_port {
	int ePortID;
	unsigned int Virtuality;
	unsigned int Security;
	unsigned int domain;
	unsigned int Distance;
	unsigned int Direction;
};

#define MTK_M4U_T_ALLOC_MVA	_IOWR('g', 4, int)
#define MTK_M4U_T_DEALLOC_MVA	_IOW('g', 5, int)
#define MTK_M4U_T_CONFIG_PORT	_IOW('g', 11, int)
#define M4U_PROT_READ		0x1
#define M4U_PROT_WRITE		0x2
#define M4U_PROT_CACHE		0x4

typedef int (*alloc_fn)(void *self, int port, unsigned long va,
			unsigned int size, unsigned int prot,
			unsigned int flags, unsigned int *mva);
typedef int (*dealloc_fn)(void *self, int port, unsigned long va,
			  unsigned int size, unsigned int mva);

static int raw_alloc_test(unsigned int port)
{
	int fd = open("/dev/m4u", O_RDWR);
	void *buf;
	struct m4u_module m;
	int ret;

	if (fd < 0) {
		std::printf("FAIL open(/proc/m4u): %s\n", std::strerror(errno));
		return 1;
	}

	buf = mmap(nullptr, 4096, PROT_READ | PROT_WRITE,
		   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf == MAP_FAILED) {
		std::printf("FAIL mmap: %s\n", std::strerror(errno));
		close(fd);
		return 1;
	}
	std::memset(buf, 0x5a, 4096);

	std::memset(&m, 0, sizeof(m));
	m.port = port;
	m.BufAddr = (unsigned long)buf;
	m.BufSize = 4096;
	m.prot = M4U_PROT_READ | M4U_PROT_WRITE | M4U_PROT_CACHE;
	m.flags = 0;

	ret = ioctl(fd, MTK_M4U_T_ALLOC_MVA, &m);
	std::printf("ALLOC port=%u va=%p size=4096 ret=%d mva=0x%x\n",
		    port, buf, ret, m.MVAStart);
	if (ret) {
		std::printf("FAIL alloc: %s\n", std::strerror(errno));
		munmap(buf, 4096);
		close(fd);
		return 1;
	}

	ret = ioctl(fd, MTK_M4U_T_DEALLOC_MVA, &m);
	std::printf("DEALLOC mva=0x%x ret=%d\n", m.MVAStart, ret);

	munmap(buf, 4096);
	close(fd);
	return ret ? 1 : 0;
}

static int raw_config_test(unsigned int port)
{
	int fd = open("/dev/m4u", O_RDWR);
	struct m4u_port p;
	int ret;

	if (fd < 0) {
		std::printf("FAIL open(/proc/m4u): %s\n", std::strerror(errno));
		return 1;
	}

	std::memset(&p, 0, sizeof(p));
	p.ePortID = (int)port;
	p.Virtuality = 1;
	p.Security = 0;
	p.domain = 0;
	p.Distance = 1;
	p.Direction = 0;

	ret = ioctl(fd, MTK_M4U_T_CONFIG_PORT, &p);
	std::printf("CONFIG_PORT port=%u (virt=1 sec=0) ret=%d errno=%d (%s)\n",
		    port, ret, ret ? errno : 0,
		    ret ? std::strerror(errno) : "ok");
	close(fd);
	return ret ? 1 : 0;
}

static int lib_test(const char *path, unsigned int port)
{
	void *h = dlopen(path, RTLD_NOW);
	void *self;
	alloc_fn alloc;
	dealloc_fn dealloc;
	int fd, ret;
	unsigned int mva = 0;
	void *buf;

	if (!h) {
		std::printf("FAIL dlopen(%s): %s\n", path, dlerror());
		return 1;
	}
	alloc = (alloc_fn)dlsym(h, "_ZN9MTKM4UDrv13m4u_alloc_mvaEimjjjPj");
	dealloc = (dealloc_fn)dlsym(h, "_ZN9MTKM4UDrv15m4u_dealloc_mvaEimjj");
	if (!alloc || !dealloc) {
		std::printf("FAIL dlsym: %s\n", dlerror());
		return 1;
	}

	fd = open("/dev/m4u", O_RDWR);
	if (fd < 0) {
		std::printf("FAIL open(/proc/m4u): %s\n", std::strerror(errno));
		return 1;
	}

	/* MTKM4UDrv's first (and only) member is int m4u_fd. */
	self = std::calloc(1, 64);
	if (!self)
		return 1;
	*(int *)self = fd;

	buf = mmap(nullptr, 4096, PROT_READ | PROT_WRITE,
		   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf == MAP_FAILED) {
		std::printf("FAIL mmap: %s\n", std::strerror(errno));
		return 1;
	}
	std::memset(buf, 0x5a, 4096);

	ret = alloc(self, (int)port, (unsigned long)buf, 4096,
		    M4U_PROT_READ | M4U_PROT_WRITE | M4U_PROT_CACHE, 0, &mva);
	std::printf("LIB alloc port=%u ret=%d mva=0x%x\n", port, ret, mva);
	if (!ret) {
		ret = dealloc(self, (int)port, (unsigned long)buf, 4096, mva);
		std::printf("LIB dealloc ret=%d\n", ret);
	}

	munmap(buf, 4096);
	free(self);
	close(fd);
	/* deliberately no dlclose(): stock libm4u's C++ teardown is not
	 * ABI-safe under newer libc++, and the process exits anyway. */
	return ret ? 1 : 0;
}

int main(int argc, char **argv)
{
	unsigned int port = 8;	/* M4U_PORT_HW_VDEC_MC_EXT, LARB1 */
	const char *lib = nullptr;
	int i;

	for (i = 1; i < argc; i++) {
		if (!std::strcmp(argv[i], "--port") && i + 1 < argc)
			port = (unsigned int)std::strtoul(argv[++i], nullptr, 0);
		else if (!std::strcmp(argv[i], "--config") && i + 1 < argc)
			return raw_config_test((unsigned int)std::strtoul(argv[++i], nullptr, 0));
		else if (!std::strcmp(argv[i], "--lib") && i + 1 < argc)
			lib = argv[++i];
		else {
			std::printf("usage: %s [--port N] [--config N] [--lib PATH]\n",
				    argv[0]);
			return 2;
		}
	}

	if (lib)
		return lib_test(lib, port);
	return raw_alloc_test(port);
}
