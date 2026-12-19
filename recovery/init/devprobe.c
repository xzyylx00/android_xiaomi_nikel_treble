typedef long s64;
#define AT_FDCWD (-100)
#define O_WRONLY 1
#define SYS_write 64
#define SYS_openat 56
#define SYS_nanosleep 101
#define SYS_getuid 174
#define SYS_setgid 144
#define SYS_setuid 146
static inline s64 sc1(long n,long a){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;__asm__ volatile("svc #0":"+r"(x0):"r"(x8):"memory");return x0;}
static inline s64 sc2(long n,long a,long b){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;register long x1 __asm__("x1")=b;__asm__ volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1):"memory");return x0;}
static inline s64 sc3(long n,long a,long b,long c){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;register long x1 __asm__("x1")=b;register long x2 __asm__("x2")=c;__asm__ volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2):"memory");return x0;}
static inline s64 sc4(long n,long a,long b,long c,long d){register long x8 __asm__("x8")=n;register long x0 __asm__("x0")=a;register long x1 __asm__("x1")=b;register long x2 __asm__("x2")=c;register long x3 __asm__("x3")=d;__asm__ volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2),"r"(x3):"memory");return x0;}
static int outfd;
static void wln(const char *s){long n=0;while(s[n])n++;sc3(SYS_write,outfd,(long)s,n);}
static void putnum(long v){ char b[32]; int i=31; b[i--]=0; int neg=v<0; if(neg){v=-v;b[i--]='-';} if(v==0)b[i--]='0'; while(v){b[i--]='0'+v%10; v/=10;} wln(&b[i+1]); }
void _start(void){
 outfd=sc4(SYS_openat,AT_FDCWD,(long)"/dev/ttyAMA0",O_WRONLY,0);
 if(outfd<0) return;
 wln("PROBE getuid="); putnum(sc1(SYS_getuid,0)); wln("\n");
 wln("PROBE setgid2000="); putnum(sc1(SYS_setgid,2000)); wln("\n");
 wln("PROBE setuid2000="); putnum(sc1(SYS_setuid,2000)); wln("\n");
 wln("PROBE getuid2="); putnum(sc1(SYS_getuid,0)); wln("\n");
 wln("PROBE done\n");
 for(;;) sc2(SYS_nanosleep,0,0);
}
