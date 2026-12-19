// A callee with a large frame is not inlined (ir_inline.c, INLINE_FRAME_MAX):
// its locals would otherwise sit in every frame of a deeply recursive caller
// and exhaust the stack. Covers the called-once path and ordinary inlining.
#include <stdio.h>
__attribute__((noinline)) int sink(char *p) { return p[12345]; }
static int F(int i) {
  char buf[1 << 20];
  buf[12345] = (char)i;
  int a = i, b = i * 3, c = i ^ 5, d = i + 7;
  a = a * 31 + b; b = b ^ (c + 1); c = c * 5 + d; d = d - a + 1;
  a = a * 31 + b; b = b ^ (c + 2); c = c * 5 + d; d = d - a + 2;
  a = a * 31 + b; b = b ^ (c + 3); c = c * 5 + d; d = d - a + 3;
  a = a * 31 + b; b = b ^ (c + 4); c = c * 5 + d; d = d - a + 4;
  a = a * 31 + b; b = b ^ (c + 5); c = c * 5 + d; d = d - a + 5;
  a = a * 31 + b; b = b ^ (c + 6); c = c * 5 + d; d = d - a + 6;
  a = a * 31 + b; b = b ^ (c + 7); c = c * 5 + d; d = d - a + 7;
  a = a * 31 + b; b = b ^ (c + 8); c = c * 5 + d; d = d - a + 8;
  a = a * 31 + b; b = b ^ (c + 9); c = c * 5 + d; d = d - a + 9;
  a = a * 31 + b; b = b ^ (c + 10); c = c * 5 + d; d = d - a + 10;
  return sink(buf) + 1 + ((a ^ b ^ c ^ d) & 1);
}
static int (*self)(int);   // recursion through a pointer: no direct self call to unroll
static int X(int depth) {
  int s = 0;
  for (int i = 0; i < depth % 3 + 1; i++) s += F(i);
  if (depth > 0) {
    int r = self(depth - 1);
    return (r * 7 + s) % 1000003;
  }
  return s;
}
int main(void) {
  self = X;
  printf("%d\n", self(3000));
  return 0;
}
