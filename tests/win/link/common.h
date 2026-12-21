// common.h - tiny Windows API declarations for the linker tests. The test
// objects are compiled by the host gcc (ELF objects, -fPIE so only PC32/PLT32/64
// relocations appear) with ms_abi on every function that crosses into Windows,
// so they exercise the PE linker independently of andoc's own ABI work.
#ifndef COMMON_H
#define COMMON_H
#define MS __attribute__((ms_abi))
#define HIDE __attribute__((visibility("hidden")))
typedef void *HANDLE;
extern MS HANDLE GetStdHandle(unsigned);
extern MS int WriteFile(HANDLE, const void *, unsigned, unsigned *, void *);
extern MS void ExitProcess(unsigned) __attribute__((noreturn));
extern MS void *LoadLibraryA(const char *);
extern MS void *GetProcAddress(void *, const char *);

// Exports a symbol the way __declspec(dllexport) is recorded in an object.
#define EXPORT(n) __asm__(".section .andoc.exports,\"\",@progbits\n\t.asciz \"" #n "\"\n\t.previous")

static inline unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static inline void out(const char *s) {
  unsigned n;
  WriteFile(GetStdHandle(-11), s, slen(s), &n, 0);
}
static inline void outnum(long v) {
  char b[24]; int i = 23; b[i] = 0; int neg = v < 0; if (neg) v = -v;
  do { b[--i] = '0' + v % 10; v /= 10; } while (v);
  if (neg) b[--i] = '-';
  out(b + i);
}
#endif
