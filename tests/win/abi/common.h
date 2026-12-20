// Shared helpers for the Windows ABI cases (tests/win/abi_check.sh). Each
// case is built twice from one source: the caller half (with main) and the
// callee half (-DABI_CALLEE, no main). No system headers: the C library
// functions used are declared here (the Windows C runtime's).
#ifndef WIN_ABI_COMMON_H
#define WIN_ABI_COMMON_H
typedef unsigned long long usize;
typedef long long i64;
typedef unsigned long long u64;
int printf(const char *, ...);
int snprintf(char *, usize, const char *, ...);
int vsnprintf(char *, usize, const char *, __builtin_va_list);
void *memset(void *, int, usize);
void *memcpy(void *, const void *, usize);
int puts(const char *);
#define va_list __builtin_va_list
#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_arg(ap, t) __builtin_va_arg(ap, t)
#define va_end(ap) __builtin_va_end(ap)
#define va_copy(d, s) __builtin_va_copy(d, s)

// Prints n bytes of p in hex. Values are compared bit for bit.
static void show_bytes(const char *tag, const void *p, int n) {
  const unsigned char *b = p;
  printf("%s:", tag);
  for (int i = 0; i < n; i++)
    printf(" %02x", b[i]);
  printf("\n");
}

// Fills n bytes of p with a deterministic pattern.
static void fill(void *p, int n, int seed) {
  unsigned char *b = p;
  for (int i = 0; i < n; i++)
    b[i] = (unsigned char)(seed * 31 + i * 17 + 3);
}
#endif
