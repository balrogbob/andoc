// Operations on memory in one instruction, and stores that cut a value off. The
// expected value is gcc's (-fwrapv).
#include "test.h"

static unsigned long h = 1469598103934665603UL;
static void add(long v) { h = (h ^ (unsigned long)v) * 1099511628211UL; }
#define T(t,n) t g##n[4]={7,(t)-3,100,(t)0x7ffffffe}; \
  __attribute__((noinline)) void n##1(t*a,long i,t x){a[i]+=x;a[i+1]-=x;a[1]&=x;a[2]|=x;a[0]^=x;} \
__attribute__((noinline)) void n##2(t*a,long i){a[i]+=200;a[i]-=1;a[1]&=0x70ff;a[2]|=128;a[0]^=-1;g##n[i]++;g##n[3]+=0x12345678;--g##n[2];} \
__attribute__((noinline)) long n##3(t*a,int*b,int x){a[0]+=x;a[1]=x-a[1];a[2]=a[2]+a[2];*b+=a[0];(*b)--;a[3]=(unsigned char)a[3];return a[0]+*b;}
T(signed char,c)T(unsigned char,uc)T(short,s)T(unsigned short,us)T(int,i)T(unsigned,u)T(long,l)T(unsigned long,ul)
#define R(t,n) {t a[4]={1,2,3,(t)0x8001};int b=5;for(int k=0;k<9;k++){n##1(a,k&1,(t)(k*77-5));n##2(a,k%3);b+=n##3(a,&b,k*1000003);}for(int k=0;k<4;k++)add((long)a[k]),add((long)g##n[k]);add(b);}
int main() {
  R(signed char, c)
  R(unsigned char, uc)
  R(short, s)
  R(unsigned short, us)
  R(int, i)
  R(unsigned, u)
  R(long, l)
  R(unsigned long, ul)
  ASSERT(1, h == 4502758770137941379UL);
  printf("OK\n");
  return 0;
}
