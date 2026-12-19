typedef long s64;
#define AT_FDCWD (-100)
#define O_WRONLY 1
#define SYS_write 64
#define SYS_openat 56
#define SYS_close 57
#define SYS_mkdirat 34
#define SYS_mount 40
#define SYS_nanosleep 101
#define SYS_pwrite64 68
#define SYS_reboot 142
static inline s64 sc1(long n, long a){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;__asm__ volatile("svc #0":"+r"(x0):"r"(x8):"memory");return x0;}
static inline s64 sc2(long n,long a,long b){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;register long x1 __asm__("x1")=b;__asm__ volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1):"memory");return x0;}
static inline s64 sc3(long n,long a,long b,long c){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;register long x1 __asm__("x1")=b;register long x2 __asm__("x2")=c;__asm__ volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2):"memory");return x0;}
static inline s64 sc4(long n,long a,long b,long c,long d){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;register long x1 __asm__("x1")=b;register long x2 __asm__("x2")=c;register long x3 __asm__("x3")=d;__asm__ volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2),"r"(x3):"memory");return x0;}
static inline s64 sc5(long n,long a,long b,long c,long d,long e){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;register long x1 __asm__("x1")=b;register long x2 __asm__("x2")=c;register long x3 __asm__("x3")=d;register long x4 __asm__("x4")=e;__asm__ volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2),"r"(x3),"r"(x4):"memory");return x0;}
static int has(const char *p){long fd=sc4(SYS_openat,AT_FDCWD,(long)p,0,0);if(fd>=0){sc1(SYS_close,fd);return 1;}return 0;}
void _start(void)
{
	char buf[64];
	int i;
	long fd;
	for(i=0;i<64;i++) buf[i]=0;
	const char *m="KERNELTEST-6.6-REACHED-INIT";
	for(i=0;m[i];i++) buf[i]=m[i];
	sc3(SYS_mkdirat,AT_FDCWD,(long)"/proc",0755);
	sc3(SYS_mkdirat,AT_FDCWD,(long)"/sys",0755);
	sc3(SYS_mkdirat,AT_FDCWD,(long)"/dev",0755);
	sc5(SYS_mount,(long)"proc",(long)"/proc",(long)"proc",0,0);
	sc5(SYS_mount,(long)"sysfs",(long)"/sys",(long)"sysfs",0,0);
	sc5(SYS_mount,(long)"devtmpfs",(long)"/dev",(long)"devtmpfs",0,0);
	for(i=0;i<50 && !has("/dev/mmcblk0p28");i++)
		sc2(SYS_nanosleep,0,100000000L);
	fd=sc4(SYS_openat,AT_FDCWD,(long)"/dev/mmcblk0p28",O_WRONLY,0);
	if(fd>=0){
		sc4(SYS_pwrite64,fd,(long)buf,64,(long)64);
		sc1(SYS_close,fd);
	}
	sc2(SYS_nanosleep,0,500000000L);
	sc4(SYS_reboot,0xfee1dead,672274793,0x01234567,0);
	for(;;) sc2(SYS_nanosleep,0,1000000000L);
}
