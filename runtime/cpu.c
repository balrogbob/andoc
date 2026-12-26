/*
 * AndoC runtime: what the processor can do (__builtin_cpu_supports,
 * __builtin_cpu_is), and __builtin___clear_cache on arm64.
 *
 * The argument says where to look: see src/cpu_builtin.c, which has the names.
 * The answers of the processor are kept; threads that ask for the first time
 * together all write the same values.
 */

#ifdef __x86_64__

enum { LEAVES = 8, LEVEL = 8 };
static unsigned regs[LEAVES][4], state;
static int ready, vendor;

static void cpuid(unsigned leaf, unsigned sub, unsigned *r) {
  __asm__("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}

static void look(void) {
  static const struct { unsigned leaf, sub; } where[LEAVES] = {
    {1, 0}, {7, 0}, {7, 1}, {0xd, 1}, {0x14, 0}, {0x19, 0}, {0x80000001, 0}, {0x80000008, 0}};
  unsigned max[4], ext[4];
  cpuid(0, 0, max);
  cpuid(0x80000000u, 0, ext);
  for (int i = 0; i < LEAVES; i++)
    if (where[i].leaf <= (where[i].leaf >> 31 ? ext[0] : max[0]))
      cpuid(where[i].leaf, where[i].sub, regs[i]);
  vendor = max[1] == 0x756e6547 ? 1 : max[1] == 0x68747541 || max[1] == 0x6f677948 ? 2 : 0;
  if (regs[0][2] >> 27 & 1) {     /* what the system saves */
    unsigned lo, hi;
    __asm__("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    state = lo;
  }
  __atomic_store_n(&ready, 1, __ATOMIC_RELEASE);
}

static int has(int leaf, int reg, unsigned bits) { return (regs[leaf][reg] & bits) == bits; }

int __andoc_cpu_supports(int code) {
  static const unsigned saved[] = {0, 6, 0xe6, 0x60000};
  if (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE))
    look();
  int leaf = code >> 9, reg = code >> 5 & 3, bit = code & 31;
  if (leaf == LEVEL) {
    if (bit >= 2 && !(has(0, 2, 1u << 0 | 1u << 9 | 1u << 13 | 1u << 19 | 1u << 20 | 1u << 23) && has(6, 2, 1)))
      return 0;
    if (bit >= 3 && !(has(0, 2, 1u << 12 | 1u << 22 | 1u << 28 | 1u << 29) && has(1, 1, 1u << 3 | 1u << 5 | 1u << 8) &&
                      has(6, 2, 1u << 5) && (state & 6) == 6))
      return 0;
    return bit < 4 || (has(1, 1, 1u << 16 | 1u << 17 | 1u << 28 | 1u << 30 | 1u << 31) && (state & 0xe6) == 0xe6);
  }
  unsigned need = saved[code >> 7 & 3];
  return (state & need) == need && has(leaf, reg, 1u << bit);
}

int __andoc_cpu_is(int which) {
  if (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE))
    look();
  return vendor == which;
}

#else

unsigned long getauxval(unsigned long);

int __andoc_cpu_supports(int code) {
  return (int)(getauxval(code >= 64 ? 26 : 16) >> (code & 63) & 1);   /* AT_HWCAP2, AT_HWCAP */
}

void __andoc_clear_cache(char *start, char *end) {
  unsigned long ctr, dline, iline, p;
  __asm__("mrs %0, ctr_el0" : "=r"(ctr));
  dline = 4ul << (ctr >> 16 & 15);
  iline = 4ul << (ctr & 15);
  if (!(ctr >> 28 & 1))            /* IDC: no cleaning needed */
    for (p = (unsigned long)start & -dline; p < (unsigned long)end; p += dline)
      __asm__("dc cvau, %0" : : "r"(p));
  __asm__("dsb ish");
  if (!(ctr >> 29 & 1))            /* DIC: no invalidation needed */
    for (p = (unsigned long)start & -iline; p < (unsigned long)end; p += iline)
      __asm__("ic ivau, %0" : : "r"(p));
  __asm__("dsb ish\n\tisb");
}

#endif
