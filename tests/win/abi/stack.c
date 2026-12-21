// Big frames and dynamic stack allocation: frames of 4 KiB and more must
// touch each page in order (the guard page below the committed stack is
// only grown by touching it), so a big frame that writes its lowest address
// first crashes without probes. Also alloca and VLAs of every size, and deep
// recursion with mid-size frames. Wine commits stack pages without the
// probes, so their presence is checked in the disassembly (fixed frames probe
// below rsp through r11 before one `sub rsp`, which the unwind info describes).
// expect-asm: frame8k orl +\$0x0,\(%r11\)
// expect-asm: frame100k orl +\$0x0,\(%r11\)
// expect-asm: frame600k orl +\$0x0,\(%r11\)
// expect-asm: vla orl +\$0x0,\(%rsp\)
// expect-asm: with_alloca orl +\$0x0,\(%rsp\)
#include "common.h"
void *_alloca(usize);

#ifdef ABI_CALLEE
int frame8k(int k) {
  volatile char a[8000];
  a[0] = (char)k;          // lowest address first
  a[7999] = 2;
  return a[0] + a[7999];
}
int frame100k(int k) {
  volatile char a[100000];
  a[0] = (char)k;
  for (int i = 4096; i < 100000; i += 4096)
    a[i] = 1;
  return a[0] + a[4096];
}
i64 frame600k(int k) {
  volatile i64 a[75000];   // 600 KB
  a[0] = k;
  a[74999] = 5;
  return a[0] + a[74999];
}
int vla(int n) {
  volatile char a[n];
  a[0] = 7;
  a[n - 1] = 3;
  return a[0] + a[n - 1];
}
int with_alloca(int n) {
  volatile char *p = __builtin_alloca(n);
  p[0] = 1;
  p[n - 1] = 2;
  volatile char *q = __builtin_alloca(n / 2 + 1);
  q[0] = 4;
  return p[0] + p[n - 1] + q[0];
}
int deep(int n, double d) {
  volatile char pad[3000];
  pad[0] = (char)n;
  if (n == 0)
    return (int)d;
  return deep(n - 1, d + 1.5) + pad[0];
}
#else
int frame8k(int);
int frame100k(int);
i64 frame600k(int);
int vla(int);
int with_alloca(int);
int deep(int, double);

int main(void) {
  printf("frame8k %d\n", frame8k(5));
  printf("frame100k %d\n", frame100k(6));
  printf("frame600k %lld\n", frame600k(7));
  int sizes[] = {1, 16, 4095, 4096, 4097, 9000, 70000, 300000};
  for (int i = 0; i < 8; i++)
    printf("vla %d %d alloca %d\n", sizes[i], vla(sizes[i]), with_alloca(sizes[i]));
  printf("deep %d\n", deep(150, 0.5));
  return 0;
}
#endif
