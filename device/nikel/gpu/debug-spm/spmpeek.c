typedef unsigned long u64;
typedef long s64;
static inline long sc6(long n,long a,long b,long c,long d,long e,long f){register long x8 asm("x8")=n;register long x0 asm("x0")=a;register long x1 asm("x1")=b;register long x2 asm("x2")=c;register long x3 asm("x3")=d;register long x4 asm("x4")=e;register long x5 asm("x5")=f;asm volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2),"r"(x3),"r"(x4),"r"(x5):"memory");return x0;}
static inline long sc3(long n,long a,long b,long c){return sc6(n,a,b,c,0,0,0);}
static int slen(const char *s){int n=0;while(s[n])n++;return n;}
static char *puthex(char *p,unsigned long v){char t[16];int i=0;if(!v){*p++='0';return p;}while(v){int d=v&15;t[i++]="0123456789abcdef"[d];v>>=4;}while(i)*p++=t[--i];return p;}
static char *puts(char *p,const char *s){while(*s)*p++=*s++;return p;}
static unsigned int rd(volatile unsigned int *base,unsigned int off){return base[off/4];}
void _start(void){
  long fd=sc3(56,-100,(long)"/dev/mem",2); /* openat AT_FDCWD O_RDWR */
  char buf[4096]; char *p=buf;
  if(fd<0){p=puts(p,"open /dev/mem failed\n");goto out;}
  volatile unsigned int *spm=(void*)sc6(222,0,0x2000,3,1,fd,0x10006000);
  volatile unsigned int *infra=(void*)sc6(222,0,0x2000,3,1,fd,0x10001000);
  volatile unsigned int *top=(void*)sc6(222,0,0x2000,3,1,fd,0x10000000);
  if((long)spm<0||(long)infra<0||(long)top<0){p=puts(p,"mmap failed\n");goto out;}
  p=puts(p,"SPM ");p=puthex(p,rd(spm,0x180));*p++=' ';p=puthex(p,rd(spm,0x184));*p++='\n';
  p=puts(p,"CTL ");p=puthex(p,rd(spm,0x334));*p++=' ';p=puthex(p,rd(spm,0x338));*p++=' ';p=puthex(p,rd(spm,0x33c));*p++='\n';
  p=puts(p,"CORE ");p=puthex(p,rd(spm,0x340));*p++=' ';p=puthex(p,rd(spm,0x344));*p++=' ';p=puthex(p,rd(spm,0x348));*p++=' ';p=puthex(p,rd(spm,0x34c));*p++='\n';
  p=puts(p,"INFRA ");p=puthex(p,rd(infra,0x220));*p++=' ';p=puthex(p,rd(infra,0x228));*p++=' ';p=puthex(p,rd(infra,0x94));*p++='\n';
  p=puts(p,"LDO ");p=puthex(p,rd(infra,0xfbc));*p++=' ';p=puthex(p,rd(infra,0xfc0));*p++=' ';p=puthex(p,rd(infra,0xfc4));*p++=' ';p=puthex(p,rd(infra,0xfc8));*p++=' ';p=puthex(p,rd(infra,0xfd8));*p++=' ';p=puthex(p,rd(infra,0xfe4));*p++='\n';
  p=puts(p,"TOP ");p=puthex(p,rd(top,0x50));*p++=' ';p=puthex(p,rd(top,0x104));*p++='\n';
out:
  long ofd=sc3(56,-100,(long)"/data/local/tmp/spm.txt",0x241); /* O_WRONLY|O_CREAT|O_TRUNC */
  if(ofd>=0){sc3(64,ofd,(long)buf,p-buf);sc3(57,ofd,0,0);} 
  long kfd=sc3(56,-100,(long)"/dev/kmsg",1);
  if(kfd>=0){sc3(64,kfd,(long)buf,p-buf);sc3(57,kfd,0,0);} 
  sc3(93,0,0,0);
}
