#!/usr/bin/env python3
"""Random programs with nested try blocks, handlers and destructors.

stress.py SEED DIR writes DIR/s.cpp, C++ for a reference compiler, and
DIR/s.c, the same program with the syntax of -fandoc-eh, where destructors and
the ends of handlers are spelled out as the C++ front end has to do it. Both
print the same trace.
"""
import random
import sys

NFUNCS = 7
NSMALL = 5       # functions small enough for the inliner
TYPES = ["int", "long", "double"]
TI = {"int": "_ZTIi", "long": "_ZTIl", "double": "_ZTId", "...": "0"}

COMMON = r"""
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned int u32;
static u32 rng, hash, rate;   // one exception in rate / 3 calls or fewer
static int fuel, lines;
static void tr(int id, u32 a, double d) {
  unsigned long long b;
  memcpy(&b, &d, 8);
  hash = (hash ^ (u32)id) * 16777619u;
  hash = (hash ^ a) * 16777619u;
  hash = (hash ^ (u32)(b ^ b >> 32)) * 16777619u;
  if (lines < 400) {
    lines++;
    printf("%d %u %g %08x\n", id, a, d, hash);
  }
}
static u32 rnd(void) {
  rng = rng * 1103515245u + 12345u;
  return rng >> 16;
}
"""

CPP = COMMON + r"""
struct G {
  int id;
  const u32 &a;
  const double &d;
  G(int id, const u32 &a, const double &d) : id(id), a(a), d(d) {}
  ~G() { tr(id, a, d); }
};
__attribute__((noinline)) static u32 maybe(u32 v) {
  switch (rnd() % rate) {
  case 0: throw (int)v;
  case 1: throw (long)v + 1;
  case 2: throw (double)v * 0.5;
  }
  return v + 3;
}
__attribute__((noinline)) static double maybe_d(double v, u32 a, int b, int c, int e, int f, int g, int h, u32 s) {
  if (rnd() % rate == 0)
    throw (int)(a + s);
  return v * 0.5 + b + c + e + f + g + h + s % 16;
}
"""

C = COMMON + r"""
extern void *__cxa_allocate_exception(unsigned long);
extern void __cxa_throw(void *, void *, void (*)(void *)) __attribute__((noreturn));
extern void *__cxa_begin_catch(void *);
extern void __cxa_end_catch(void);
extern void __cxa_rethrow(void) __attribute__((noreturn));
extern void *_ZTIi[], *_ZTIl[], *_ZTId[];
#define THROW(T, ti, v) do { T *p_ = __cxa_allocate_exception(sizeof(T)); *p_ = (v); __cxa_throw(p_, ti, 0); } while (0)
__attribute__((noinline)) static u32 maybe(u32 v) {
  switch (rnd() % rate) {
  case 0: THROW(int, _ZTIi, (int)v);
  case 1: THROW(long, _ZTIl, (long)v + 1);
  case 2: THROW(double, _ZTId, (double)v * 0.5);
  }
  return v + 3;
}
__attribute__((noinline)) static double maybe_d(double v, u32 a, int b, int c, int e, int f, int g, int h, u32 s) {
  if (rnd() % rate == 0)
    THROW(int, _ZTIi, (int)(a + s));
  return v * 0.5 + b + c + e + f + g + h + s % 16;
}
"""


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.cpp, self.c = [], []
        self.ind = 1
        self.n = 0
        self.scopes = []      # innermost last: ("guard", c destructor), ("catch",), ("loop",)
        self.kinds = [self.r.choice(["plain", "plain", "inline", "vla", "variadic", "big"])
                      for _ in range(NFUNCS)] + ["small"] * NSMALL

    def id(self):
        self.n += 1
        return self.n

    def both(self, s):
        self.put(s, s)

    def put(self, cpp, c):
        if cpp is not None:
            self.cpp.append("  " * self.ind + cpp)
        if c is not None:
            self.c.append("  " * self.ind + c)

    def u(self):
        return "u%d" % self.r.randrange(2 if self.small else 6)

    def d(self):
        return "d%d" % self.r.randrange(1 if self.small else 4)

    def call(self):
        """An expression that may throw, of type u32 or double."""
        r, k = self.r, self.r.random()
        if k < 0.35 and not self.small and r.random() < 0.6:
            return "f%d(%s, %s)" % (r.randrange(NFUNCS, NFUNCS + NSMALL), self.u(), self.d()), False
        if k < 0.35 or self.f in (NFUNCS - 1, NFUNCS + NSMALL - 1):
            return "maybe(%s + %d)" % (self.u(), r.randrange(9)), False
        if k < 0.55:
            return "maybe_d(%s, %s, 1, %d, 3, 4, 5, 6, %s)" % (self.d(), self.u(), r.randrange(9), self.u()), True
        g = r.randrange(self.f + 1, NFUNCS + NSMALL if self.small else NFUNCS)
        if self.kinds[g] == "variadic":
            return "f%d(%s, %s, (int)%s, %s)" % (g, self.u(), self.d(), self.u(), self.d()), False
        return "f%d(%s, %s)" % (g, self.u(), self.d()), False

    def leave(self, upto):
        """C only: what C++ does on a jump out of the scopes above index upto."""
        for s in reversed(self.scopes[upto:]):
            if s[0] == "guard":
                self.put(None, "__andoc_nothrow(%s);" % s[1])
            elif s[0] == "catch":
                self.put(None, "__andoc_nothrow(__cxa_end_catch());")

    def stmt(self, depth):
        r, k = self.r, self.r.random()
        if k < 0.30:
            e, is_d = self.call()
            v = self.d() if is_d else self.u()
            self.both("%s %s %s;" % (v, r.choice(["=", "+="]), e))
        elif k < 0.42:
            self.both("%s = %s * %du + %s;" % (self.u(), self.u(), r.randrange(3, 99), self.u()))
        elif k < 0.50:
            self.both("%s = %s * 0.25 + %s;" % (self.d(), self.d(), self.d()))
        elif k < 0.55:
            self.both("tr(%d, %s, %s);" % (self.id(), self.u(), self.d()))
        elif k < 0.60:
            i, a, d = self.id(), self.u(), self.d()
            self.both("if (%s %% %d == 0) {" % (self.u(), r.randrange(3, 9)))
            self.ind += 1
            loops = [i for i, s in enumerate(self.scopes) if s[0] == "loop"]
            if loops and r.random() < 0.6:
                self.leave(loops[-1])
                self.both(r.choice(["break;", "continue;"]))
            else:
                v = self.u()
                self.put(None, "u32 r_ = %s;" % v)
                self.leave(0)
                self.put("return %s;" % v, "return r_;")
            self.ind -= 1
            self.both("}")
        elif depth == 0:
            self.both("%s ^= %s >> %d;" % (self.u(), self.u(), r.randrange(1, 9)))
        elif k < 0.68:
            i = self.id()
            self.both("for (int k%d = 0; k%d < %d; k%d++) {" % (i, i, r.randrange(2, 4), i))
            self.scopes.append(("loop",))
            self.block(depth - 1)
            self.scopes.pop()
            self.both("}")
        elif k < 0.74:
            self.both("if (%s & %d) {" % (self.u(), 1 << r.randrange(5)))
            self.block(depth - 1)
            self.both("} else {")
            self.block(depth - 1)
            self.both("}")
        elif k < 0.86:
            self.guard(depth)
        else:
            self.trys(depth)

    def guard(self, depth):
        i, a, d = self.id(), self.u(), self.d()
        dtor = "tr(%d, %s, %s)" % (i, a, d)
        self.put("{ G g%d(%d, %s, %s);" % (i, i, a, d), "{ void *p%d; int s%d; __andoc_try {" % (i, i))
        self.scopes.append(("guard", dtor))
        self.block(depth - 1)
        self.scopes.pop()
        self.put(None, "} __andoc_catch(p%d, s%d; ; cleanup) { __andoc_nothrow(%s); __andoc_resume; }" % (i, i, dtor))
        self.put("}", "__andoc_nothrow(%s); }" % dtor)

    def trys(self, depth):
        r, i = self.r, self.id()
        self.put("try {", "{ void *p%d; int s%d; __andoc_try {" % (i, i))
        self.block(depth - 1)
        types = r.sample(TYPES, r.randrange(1, 4))
        if r.random() < 0.3:
            types[-1] = "..."
        self.put(None, "} __andoc_catch(p%d, s%d; %s;) {" % (i, i, ", ".join(TI[t] for t in types)))
        for n, t in enumerate(types):
            h, v = self.id(), self.u()
            self.put("} catch (%s) {" % ("..." if t == "..." else "%s e%d" % (t, h)),
                     "%sif (s%d == __andoc_sel(%s)) { void *q%d = __andoc_nothrow(__cxa_begin_catch(p%d));"
                     % ("} else " if n else "", i, TI[t], h, i))
            self.put(None, "%s void *hp%d; int hs%d; __andoc_try {"
                     % ("(void)q%d;" % h if t == "..." else "%s e%d = *(%s *)q%d;" % (t, h, t, h), h, h))
            self.ind += 1
            if t != "...":
                self.both("%s += (u32)e%d;" % (v, h))
            self.ind -= 1
            self.scopes.append(("catch",))
            self.block(depth - 1)
            if r.random() < 0.25:
                self.ind += 1
                self.put("if (%s & 1) throw;" % v, "if (%s & 1) __cxa_rethrow();" % v)
                self.ind -= 1
            self.scopes.pop()
            self.put(None, "} __andoc_catch(hp%d, hs%d; ; cleanup) { __cxa_end_catch(); __andoc_resume; }" % (h, h))
            self.put(None, "__cxa_end_catch();")
        self.put("}", "} } }")

    def block(self, depth):
        self.ind += 1
        for _ in range(self.r.randrange(1, 3) if self.small else self.r.randrange(2, 6)):
            self.stmt(depth)
        self.ind -= 1

    def func(self, f):
        self.f = f
        kind = self.kinds[f]
        self.small = kind == "small"
        params = "u32 a, double b" + (", ..." if kind == "variadic" else "")
        attr = "static inline " if kind in ("inline", "small") else "static __attribute__((noinline)) "
        self.ind = 0
        self.both("%su32 f%d(%s) {" % (attr, f, params))
        self.ind = 1
        if self.small:
            self.both("u32 u0 = a, u1 = %d; double d0 = b;" % f)
            self.block(2)
            self.both("return u0 ^ u1;")
            self.ind = 0
            self.both("}")
            return
        self.both("u32 u0 = a, u1 = a + 1, u2 = a * 3, u3 = 7, u4 = a ^ 21, u5 = %d;" % f)
        self.both("double d0 = b, d1 = b + 1, d2 = 0.5, d3 = b * 0.25;")
        self.both("if (--fuel < 0) return a;")
        if kind == "vla":
            self.both("signed char *v1 = (signed char *)__builtin_alloca(a % 64 + 1); v1[a % 64] = (signed char)a;")
            self.both("char v2[a % 100 + 1]; memset(v2, 3, sizeof v2);")
        elif kind == "variadic":
            self.both("va_list ap; va_start(ap, b); u3 = (u32)va_arg(ap, int); d2 = va_arg(ap, double); va_end(ap);")
        elif kind == "big":
            self.both("volatile char big[70000]; big[a % 70000] = 1; big[69999] = 2;")
        self.block(4)
        if kind == "vla":
            self.both("u1 += (u32)(v1[a % 64] + v2[a % 100]);")
        elif kind == "big":
            self.both("u1 += (u32)big[69999];")
        self.both("tr(%d, u0 ^ u1 ^ u2 ^ u3 ^ u4 ^ u5, d0 + d1 + d2 + d3);" % self.id())
        self.both("return u0 + u1;")
        self.ind = 0
        self.both("}")

    def program(self):
        for f in reversed(range(NFUNCS + NSMALL)):
            self.func(f)
        self.ind = 0
        self.put("int main() {", "int main(void) {")
        self.ind = 1
        self.both("for (u32 seed = 1; seed <= 60; seed++) {")
        self.both("  rng = seed * 7919u; fuel = 300; rate = 5 + seed % 6 * 9; lines = 0; hash = seed;")
        call = "f0(seed, 1.5%s)" % (", 1, 2.5" if self.kinds[0] == "variadic" else "")
        self.put("  try { tr(0, %s, 0); } catch (...) { tr(-1, 0, 0); }" % call, "  void *p; int s;")
        self.put(None, "  __andoc_try { tr(0, %s, 0); } __andoc_catch(p, s; 0;) { __cxa_begin_catch(p); tr(-1, 0, 0); __cxa_end_catch(); }" % call)
        self.both('  printf("= %08x\\n", hash);')
        self.both("}")
        self.both("return 0;")
        self.ind = 0
        self.both("}")


def main():
    seed, out = int(sys.argv[1]), sys.argv[2]
    g = Gen(seed)
    g.program()
    with open(out + "/s.cpp", "w") as f:
        f.write(CPP + "\n".join(g.cpp) + "\n")
    with open(out + "/s.c", "w") as f:
        f.write(C + "\n".join(g.c) + "\n")


if __name__ == "__main__":
    main()
