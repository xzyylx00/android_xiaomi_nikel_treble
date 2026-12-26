typedef unsigned long u64;
static inline long sc6(long n,long a,long b,long c,long d,long e,long f){register long x8 asm("x8")=n;register long x0 asm("x0")=a;register long x1 asm("x1")=b;register long x2 asm("x2")=c;register long x3 asm("x3")=d;register long x4 asm("x4")=e;register long x5 asm("x5")=f;asm volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2),"r"(x3),"r"(x4),"r"(x5):"memory");return x0;}
static inline long sc3(long n,long a,long b,long c){return sc6(n,a,b,c,0,0,0);}
static char *puthex(char *p,unsigned long v){char t[16];int i=0;if(!v){*p++='0';return p;}while(v){int d=v&15;t[i++]="0123456789abcdef"[d];v>>=4;}while(i)*p++=t[--i];return p;}
static char *puts(char *p,const char *s){while(*s)*p++=*s++;return p;}
static unsigned int rd(volatile unsigned int *b,unsigned int o){return b[o/4];}
static void wr(volatile unsigned int *b,unsigned int o,unsigned int v){b[o/4]=v;__asm__ __volatile__("dsb sy":::"memory");}
static void nsleep(long ms){struct {long s,n;} ts={ms/1000,(ms%1000)*1000000L};sc3(162,(long)&ts,0,0);}
static char *row(char *p,const char *n,volatile unsigned int *b,unsigned int o){p=puts(p,n);*p++=' ';p=puthex(p,rd(b,o));*p++='\n';return p;}
static char *row2(char *p,const char *n,volatile unsigned int *b,unsigned int o,unsigned int o2){p=puts(p,n);*p++=' ';p=puthex(p,rd(b,o));*p++=' ';p=puthex(p,rd(b,o2));*p++='\n';return p;}
static int pollbit(volatile unsigned int *spm,unsigned int mask,long ms){for(int i=0;i<ms/10;i++){if((rd(spm,0x180)&mask)==mask && (rd(spm,0x184)&mask)==mask)return 1;nsleep(10);}return 0;}
void _start(void){
  char mode='1'; long f=sc3(56,-100,(long)"/data/local/tmp/spmmode",0);
  if(f>=0){sc3(63,f,(long)&mode,1);sc3(57,f,0,0);}
  long fd=sc3(56,-100,(long)"/dev/mem",2);
  char buf[4096]; char *p=buf;
  if(fd<0){p=puts(p,"open mem fail\n");goto out;}
  volatile unsigned int *spm=(void*)sc6(222,0,0x2000,3,1,fd,0x10006000);
  volatile unsigned int *infra=(void*)sc6(222,0,0x2000,3,1,fd,0x10001000);
  if((long)spm<0||(long)infra<0){p=puts(p,"mmap fail\n");goto out;}
  p=puts(p,"mode=");*p++=mode;*p++='\n';
  p=row2(p,"INIT PWR",spm,0x180,0x184);
  p=row(p,"INIT 334",spm,0x334); p=row(p,"INIT 338",spm,0x338); p=row(p,"INIT 33c",spm,0x33c);
  p=row(p,"INIT infra94",infra,0x94);
  /* enable infra_mfg_vcg gate (set bit14 at 0x88) */
  wr(infra,0x88,1u<<14); nsleep(5);
  p=row(p,"VCG infra94",infra,0x94);
  wr(spm,0x0,0x0b160001); nsleep(2);
  /* power async: full final state first */
  wr(spm,0x334,0x0d); nsleep(20);
  int aok=pollbit(spm,1u<<13,300);
  p=puts(p,aok?"ASYNC ACK OK\n":"ASYNC ACK FAIL\n");
  p=row2(p,"ASYNC PWR",spm,0x180,0x184); p=row(p,"ASYNC 334",spm,0x334);
  if(aok){
    if(mode=='1'){ wr(spm,0x338,0x0d); nsleep(20); }
    else if(mode=='2'){ wr(spm,0x338,0x1e); nsleep(20); }
    else if(mode=='3'){ wr(spm,0x338,0x1f); nsleep(20); }
    else if(mode=='4'){ wr(spm,0x338,0x0f); nsleep(20); }
    else { wr(spm,0x338,0x0d); nsleep(20); }
    int mok=pollbit(spm,1u<<12,800);
    p=puts(p,mok?"MFG ACK OK\n":"MFG ACK FAIL\n");
    p=row2(p,"MFG PWR",spm,0x180,0x184);
    p=row(p,"MFG 338",spm,0x338); p=row(p,"MFG 33c",spm,0x33c);
    p=row(p,"MFG 334",spm,0x334);
    if(mok){
      wr(spm,0x33c,rd(spm,0x33c)&~3u); nsleep(10);
      p=row(p,"MFG 33c cleared",spm,0x33c);
    }
  }
  if(mode=='0'){
    p=puts(p,"keep state\n");
  } else {
    wr(spm,0x338,0x12); wr(spm,0x334,0x12); wr(spm,0x33c,0xf300ff); nsleep(10);
    p=row2(p,"RESTORE PWR",spm,0x180,0x184);
    p=row(p,"RESTORE 338",spm,0x338); p=row(p,"RESTORE 334",spm,0x334);
  }
  out:
  sc3(64,1,(long)buf,p-buf);
  sc3(93,0,0,0);
}
