/*
 * Minimal /dev/Vcodec power smoke test for the nikel 6.6 port.
 *
 * Issues VCODEC_LOCKHW (which calls vdec_power_on()/venc_power_on() ->
 * pm_runtime_get_sync -> VDEC/VENC MTCMOS), optionally holds, then
 * VCODEC_UNLOCKHW (IRQ off + power off).
 *
 *   vcodec_power_test dec [hold_seconds]
 *   vcodec_power_test enc [hold_seconds]
 *
 * Build (arm64, NDK r27c):
 *   $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang \
 *       -O2 -o vcodec_power_test vcodec_power_test.c
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define MFV_IOC_MAGIC 'M'
#define VCODEC_LOCKHW   _IOW(MFV_IOC_MAGIC, 0x0d, unsigned int)
#define VCODEC_UNLOCKHW _IOW(MFV_IOC_MAGIC, 0x33, unsigned int)

/* Enumerated in val_types_public.h. */
#define VAL_DRIVER_TYPE_H264_ENC 5
#define VAL_DRIVER_TYPE_H264_DEC 6

typedef struct {
	void *pvHandle;
	uint32_t u4HandleSize;
	void *pvLock;
	uint32_t u4TimeoutMs;
	void *pvReserved;
	uint32_t u4ReservedSize;
	int32_t eDriverType;
	int32_t bSecureInst;
} val_hw_lock_t;

_Static_assert(sizeof(val_hw_lock_t) == 56, "VAL_HW_LOCK_T layout");

#define VCODEC_IOCTL_OK 255

static int do_lock(int fd, val_hw_lock_t *l)
{
	int ret;

	errno = 0;
	ret = ioctl(fd, VCODEC_LOCKHW, l);
	printf("LOCKHW type=%d ret=%d (kernel success marker %d) errno=%d\n",
	       l->eDriverType, ret, VCODEC_IOCTL_OK, errno);
	return (ret == VCODEC_IOCTL_OK) ? 0 : (ret < 0 ? -1 : ret);
}

static int do_unlock(int fd, val_hw_lock_t *l)
{
	int ret;

	errno = 0;
	ret = ioctl(fd, VCODEC_UNLOCKHW, l);
	printf("UNLOCKHW type=%d ret=%d errno=%d\n", l->eDriverType, ret, errno);
	return (ret == VCODEC_IOCTL_OK) ? 0 : (ret < 0 ? -1 : ret);
}

int main(int argc, char **argv)
{
	val_hw_lock_t l;
	void *buf;
	int fd, hold = 0, ret;

	if (argc < 2) {
		fprintf(stderr, "usage: %s dec|enc [hold_seconds]\n", argv[0]);
		return 2;
	}

	memset(&l, 0, sizeof(l));
	if (!strcmp(argv[1], "dec"))
		l.eDriverType = VAL_DRIVER_TYPE_H264_DEC;
	else if (!strcmp(argv[1], "enc"))
		l.eDriverType = VAL_DRIVER_TYPE_H264_ENC;
	else {
		fprintf(stderr, "unknown mode %s\n", argv[1]);
		return 2;
	}
	if (argc > 2)
		hold = atoi(argv[2]);

	fd = open("/dev/Vcodec", O_RDWR);
	if (fd < 0) {
		printf("FAIL open(/dev/Vcodec): %s\n", strerror(errno));
		return 1;
	}

	/* pvHandle must have a VMA; pmem_user_v2p_video() resolves it. */
	buf = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
		   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf == MAP_FAILED) {
		printf("FAIL mmap: %s\n", strerror(errno));
		close(fd);
		return 1;
	}

	l.pvHandle = buf;
	l.u4HandleSize = 4096;
	l.u4TimeoutMs = 1000;
	l.bSecureInst = 0; /* VAL_FALSE: non-secure instance */

	ret = do_lock(fd, &l);
	if (ret) {
		/* still try to release anything half-taken */
		do_unlock(fd, &l);
		munmap(buf, 4096);
		close(fd);
		return 1;
	}

	if (hold > 0) {
		printf("holding %d s (MTCMOS should be on now)\n", hold);
		sleep(hold);
	}

	ret = do_unlock(fd, &l);

	munmap(buf, 4096);
	close(fd);
	return ret ? 1 : 0;
}
