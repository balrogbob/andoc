// Block copies and zeroing of many sizes, also as arguments and results. The
// expected value is gcc's.
#include "test.h"
#include <string.h>
#define T(n) struct S##n{unsigned char b[n];}; __attribute__((noinline)) void c##n(struct S##n*a,struct S##n*b){*a=*b;} __attribute__((noinline)) void z##n(struct S##n*a){memset(a,0,n);} \
  __attribute__((noinline)) unsigned p##n(int q,struct S##n s,struct S##n t){unsigned h=q;for(int i=0;i<n;i++)h=h*31+s.b[i]*3+t.b[n-1-i];return h;} struct S##n r##n(struct S##n*a){return a[1];}
#define A T(1)T(7)T(8)T(12)T(16)T(17)T(24)T(31)T(33)T(40)T(63)T(64)T(65)T(72)T(80)T(81)T(95)T(127)T(128)T(200)T(600)T(1000)
A
#undef T
#define T(n) {static struct S##n v[4];for(int i=0;i<4*n;i++)((unsigned char*)v)[i]=i*7+n;c##n(v+1,v+3);struct S##n x=r##n(v+1),y=v[2];unsigned h=p##n(n,x,y);z##n(v+2);for(int i=0;i<4*n;i++)h=h*31+((unsigned char*)v)[i];all=all*31+h;}
int main(void) {
  unsigned all = 0;
  A
  ASSERT((int)1141136159u, (int)all);
  printf("OK\n");
  return 0;
}
