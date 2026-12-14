/*
 * 32/64-bit M4U ALLOC ABI probe.
 *
 * Prints the userspace struct layout and the ioctl command, performs one
 * ALLOC_MVA/DEALLOC_MVA pair and dumps every field afterwards so the kernel
 * side write-back lands in a known slot.  Used to find out which handler the
 * 32-bit path reaches.
 */
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

#define MTK_M4U_T_ALLOC_MVA	_IOWR('g', 4, int)
#define MTK_M4U_T_DEALLOC_MVA	_IOW('g', 5, int)
#define M4U_PROT_READ		0x1
#define M4U_PROT_WRITE		0x2
#define M4U_PROT_CACHE		0x4

int main(void)
{
	struct m4u_module m;
	void *buf;
	int fd, ret;

	std::printf("sizeof(struct)=%zu off(BufAddr)=%zu off(MVAStart)=%zu\n",
		    sizeof(m), offsetof(struct m4u_module, BufAddr),
		    offsetof(struct m4u_module, MVAStart));
	std::printf("ALLOC=0x%08x DEALLOC=0x%08x\n",
		    (unsigned)MTK_M4U_T_ALLOC_MVA, (unsigned)MTK_M4U_T_DEALLOC_MVA);

	fd = open("/dev/m4u", O_RDWR);
	if (fd < 0) {
		std::printf("open: %s\n", std::strerror(errno));
		return 1;
	}

	buf = mmap(nullptr, 4096, PROT_READ | PROT_WRITE,
		   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	std::printf("mmap=%p\n", buf);
	std::memset(buf, 0x5a, 4096);

	std::memset(&m, 0, sizeof(m));
	m.port = 8;
	m.BufAddr = (unsigned long)buf;
	m.BufSize = 4096;
	m.prot = M4U_PROT_READ | M4U_PROT_WRITE | M4U_PROT_CACHE;

	errno = 0;
	ret = ioctl(fd, MTK_M4U_T_ALLOC_MVA, &m);
	std::printf("ALLOC ret=%d errno=%d (%s)\n", ret, ret ? errno : 0,
		    ret ? std::strerror(errno) : "ok");
	std::printf("after: port=%u BufAddr=0x%lx BufSize=%u prot=0x%x "
		    "MVAStart=0x%x MVAEnd=0x%x flags=0x%x\n",
		    m.port, m.BufAddr, m.BufSize, m.prot, m.MVAStart,
		    m.MVAEnd, m.flags);

	errno = 0;
	ret = ioctl(fd, MTK_M4U_T_DEALLOC_MVA, &m);
	std::printf("DEALLOC ret=%d errno=%d (%s)\n", ret, ret ? errno : 0,
		    ret ? std::strerror(errno) : "ok");
	std::printf("after: port=%u BufAddr=0x%lx BufSize=%u prot=0x%x "
		    "MVAStart=0x%x MVAEnd=0x%x flags=0x%x\n",
		    m.port, m.BufAddr, m.BufSize, m.prot, m.MVAStart,
		    m.MVAEnd, m.flags);
	close(fd);
	return 0;
}
