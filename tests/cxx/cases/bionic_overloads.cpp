// How Android's headers overload C functions with Clang's attributes.
typedef __SIZE_TYPE__ size_t;
extern "C" int printf(const char *, ...);
extern "C" void *memchr(const void *, int, size_t) noexcept;
extern "C" int pair(int a, int b[2]) { return a + b[1]; }
extern "C" { __attribute__((used)) int real_ctl(int fd, int op, ...) { return fd * 100 + op; } }
#ifdef __andoc__
extern "C" {
int ctl(int, int, ...) __asm__("real_ctl");
int ctl(int, int, ...) __attribute__((__overloadable__)) __attribute__((__enable_if__(1, ""))) __asm__("real_ctl");
int ctl(int, unsigned, ...) __attribute__((overloadable)) __attribute__((enable_if(1, ""))) __asm__("real_ctl");
int pair(int, int[_Nonnull 2]);
int first(int[_Nonnull]);
}
#define PREFER __attribute__((__enable_if__(true, "preferred overload"))) __attribute__((__enable_if__(true, "")))
extern "C++" {
inline __attribute__((__always_inline__)) void *memchr(void *s, int c, size_t n) PREFER { return __builtin_memchr(s, c, n); }
inline __attribute__((__always_inline__)) const void *memchr(const void *s, int c, size_t n) PREFER { return __builtin_memchr(s, c, n); }
}
int never(int) __attribute__((enable_if(false, "")));
#else
int ctl(int a, int b) { return real_ctl(a, b); }
int ctl(int a, unsigned b) { return real_ctl(a, b); }
extern "C" int first(int *);
inline void *memchr(void *s, int c, size_t n) { return __builtin_memchr(s, c, n); }
#define memchr(s, c, n) memchr(const_cast<char *>(s), c, n)
#endif
int never(long) { return 1; }
extern "C" int first(int *p) { return p[0]; }
template<int N> int dep(int (&a)[N]) { return pair(N, a); }
int main() {
  char b[] = "hello"; const char *cb = b; int a[2] = {3, 4};
  char *p = (char *)memchr(b, 'l', 5); const void *q = memchr(cb, 'o', 5);
  printf("%d %d\n", (int)(p - b), (int)((const char *)q - b));
  printf("%d %d %d %d %d %d\n", ctl(1, 2), ctl(1, 2u), pair(1, a), first(a), dep(a), never(1));
}
