typedef unsigned long u64;
typedef long s64;
static inline long sc6(long n,long a,long b,long c,long d,long e,long f){register long x8 asm("x8")=n;register long x0 asm("x0")=a;register long x1 asm("x1")=b;register long x2 asm("x2")=c;register long x3 asm("x3")=d;register long x4 asm("x4")=e;register long x5 asm("x5")=f;asm volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2),"r"(x3),"r"(x4),"r"(x5):"memory");return x0;}
static inline long sc3(long n,long a,long b,long c){return sc6(n,a,b,c,0,0,0);}
static char *puthex(char *p,unsigned long v){char t[16];int i=0;if(!v){*p++='0';return p;}while(v){int d=v&15;t[i++]="0123456789abcdef"[d];v>>=4;}while(i)*p++=t[--i];return p;}
static char *puts(char *p,const char *s){while(*s)*p++=*s++;return p;}
static unsigned int rd(volatile unsigned int *base,unsigned int off){return base[off/4];}
static char *row(char *p,const char *name,volatile unsigned int *b,unsigned int o){p=puts(p,name);*p++=' ';p=puthex(p,rd(b,o));*p++='\n';return p;}
static char *row2(char *p,const char *name,volatile unsigned int *b,unsigned int o,unsigned int o2){p=puts(p,name);*p++=' ';p=puthex(p,rd(b,o));*p++=' ';p=puthex(p,rd(b,o2));*p++='\n';return p;}
void _start(void){
  long fd=sc3(56,-100,(long)"/dev/mem",2);
  char buf[4096]; char *p=buf;
  if(fd<0){p=puts(p,"open /dev/mem failed\n");goto out;}
  volatile unsigned int *spm=(void*)sc6(222,0,0x2000,3,1,fd,0x10006000);
  volatile unsigned int *infra=(void*)sc6(222,0,0x2000,3,1,fd,0x10001000);
  volatile unsigned int *top=(void*)sc6(222,0,0x2000,3,1,fd,0x10000000);
  volatile unsigned int *mfg=(void*)sc6(222,0,0x2000,3,1,fd,0x13000000);
  if((long)spm<0||(long)infra<0||(long)top<0||(long)mfg<0){p=puts(p,"mmap failed\n");goto out;}
  p=row2(p,"PWR_STATUS",spm,0x180,0x184);
  p=row(p,"POWERON_CONFIG",spm,0x0);
  p=row(p,"MFG_OLD_214",spm,0x214);
  p=row(p,"MFG_ASYNC_334",spm,0x334);
  p=row(p,"MFG_338",spm,0x338);
  p=row(p,"MFG_SRAM_33c",spm,0x33c);
  p=row(p,"CORE0",spm,0x340); p=row(p,"CORE1",spm,0x344);
  p=row(p,"CORE2",spm,0x348); p=row(p,"CORE3",spm,0x34c);
  p=row2(p,"TOPAXI_PROT",infra,0x220,0x228);
  p=row(p,"TOPAXI_STA0",infra,0x224);
  p=row(p,"GPULDO_EN",infra,0xfbc);
  p=row(p,"GPULDO_VOSEL03",infra,0xfc0);
  p=row(p,"GPULDO_VOSEL47",infra,0xfc4);
  p=row(p,"GPULDO_VOSEL8",infra,0xfc8);
  p=row(p,"GPULDO_RSV07",infra,0xfd8);
  p=row(p,"GPULDO_RSV8",infra,0xfe4);
  p=row2(p,"MFG_TOP_0_4",mfg,0x0,0x4);
  p=row(p,"MFG_RESET_C",mfg,0xc);
  p=row(p,"MFG_ASYNC_1c",mfg,0x1c);
  p=row2(p,"MFG_DEBUG",mfg,0x180,0x184);
  p=row(p,"MFG_PMU_3e0",mfg,0x3e0);
  p=row(p,"TOPCK_MFG52M",top,0x0);
out:
  long ofd=sc3(56,-100,(long)"/data/local/tmp/spm.txt",0x241);
  if(ofd>=0){sc3(64,ofd,(long)buf,p-buf);sc3(57,ofd,0,0);}
  long kfd=sc3(56,-100,(long)"/dev/kmsg",1);
  if(kfd>=0){sc3(64,kfd,(long)buf,p-buf);sc3(57,kfd,0,0);}
  sc3(93,0,0,0);
}
