# Component: end-to-end C test suite

Files: `tests/c/*.c`, `tests/c/test.h`, `tests/c/abi_helper.c`,
`tests/run_c_tests.sh`.

These tests check the whole compiler (preprocessor, parser, code
generators) by compiling C programs with `andoc -c`, linking the object with
the host toolchain and running it. They are written now, before the compiler
exists, and must first be validated with gcc: the runner has a
`--self-check` mode that compiles everything with gcc/aarch64-linux-gnu-gcc
instead of andoc; every test must pass in that mode on both
architectures before you finish.

## test.h

A tiny framework without any libc headers beyond what tests need:

```c
#define ASSERT(want, got) assert_eq(want, got, #got, __FILE__, __LINE__)
void assert_eq(long want, long got, const char *code, const char *file, int line);
#define ASSERT_DBL(want, got) ... // exact comparison of doubles, prints both
#define ASSERT_STR(want, got) ...
int printf(const char *, ...); int strcmp(const char *, const char *); ...
```
`assert_eq` and friends live in `tests/c/common.c` (compiled by the host
compiler, not by andoc, so a broken andoc can't hide failures). On
failure print `file:line: code => want expected but got got` and
`exit(1)`; each test's `main` prints `OK` at the end.

## Tests (one feature area per file, many cases each)

`arith.c` (all integer operators, every width and signedness, promotions,
overflow wrap of unsigned, division/modulo with negatives, shifts),
`compare.c`, `control.c` (if/for/while/do/break/continue/goto/switch with
fallthrough, case ranges, nested switches, labels as values + computed
goto), `pointer.c` (arithmetic, comparison, arrays of pointers, pointer to
array, multi-dim arrays), `function.c` (recursion, many args — 10+ ints,
10+ doubles mixed —, function pointers, K&R definitions, implicit int
return promotion of char/short/bool returns, `static` functions),
`struct.c` (layout, nested, anonymous members, copy, assignment, arrays of
structs, flexible array members, bitfields of every kind incl. signed
widths and packed), `union.c`, `init.c` (local and global initializers,
designated, nested, ranges, strings, compound literals, global pointers
into globals/arrays/strings/functions, `const` tables), `string.c`
(escapes, prefixes `L u U u8`, concatenation, sizeof), `float.c` (float
and double arithmetic, conversions to/from every int type incl. large
unsigned 64-bit values, NaN comparisons, -0.0, rounding of casts),
`varargs.c` (functions with `...` called by andoc code and by the host
`vsnprintf` / own va_list walkers: ints, doubles, structs, mixed, more
than 8 args, va_copy), `abi.c` (calls into `abi_helper.c` — compiled by
the host compiler — with structs by value of many shapes: {char}, {short,
char}, {int,int}, {long,long}, {long,long,long} (memory), {double},
{float,float}, {float,float,float} (x86_64 mixed eightbytes), {double,
double}, {double,long}, {long,double}, {float,int}, {char[3]}, HFAs
{float×4}, {double×3}, {double×4}, structs with arrays, unions; as
parameters (alone and after 6/8 other args so they spill), and as return
values; and callbacks: the helper calls function pointers to andoc
functions with the same shapes; variadic calls to the helper),
`builtin.c` (every builtin in docs/components/parser.md that can be tested
at run time: clz/ctz/popcount/ffs/parity/bswap, overflow builtins with
mixed types, expect, constant_p, offsetof, types_compatible_p,
choose_expr, isnan/isinf/signbit/fpclassify, huge_val/inf/nan, alloca,
frame_address), `atomic.c` (`__atomic_*`, `__sync_*`, `<stdatomic.h>`),
`tls.c` (`_Thread_local` / `__thread` in two threads with pthreads),
`vla.c` (VLAs, sizeof, VLAs in loops: the stack must not grow without
bound, alloca), `gnu.c` (statement expressions, typeof, `?:` without middle,
`__attribute__` aligned/packed/weak/constructor/section/alias, zero-length
arrays, case ranges, `__extension__`, local labels), `generic.c`
(`_Generic`, `_Static_assert`, `_Alignas`, `_Alignof`, `_Noreturn`),
`preproc.c` (stringize, paste, variadic macros, `__VA_OPT__`, `#if`
arithmetic, `__COUNTER__`, `__has_include`, `__has_builtin`, `_Pragma`),
`libc.c` (calls to `qsort` with an andoc comparator, `snprintf` with many
formats, `strtod`, `memcpy`, `setjmp`/`longjmp`, `errno`, `getenv`),
`longdouble.c` (long double arithmetic, conversions, printing via
`(double)`; skipped on x86_64 Linux by the runner because glibc uses x87
there), `inline.c` (`static inline` functions defined in headers and never
called must not produce undefined references; `extern inline`; C99 inline
rules), `bigframe.c` (locals > 4 KiB and > 64 KiB, offsets that need large
immediates, deep expression nesting so the push stack is deep, 200 local
variables).

Each file is a standalone program: `#include "test.h"` and a `main` that
runs all its cases. Use only standard C11 + GNU extensions that both gcc
and the andoc spec support. Make the tests precise: assert exact values.

## Runner `tests/run_c_tests.sh`

```
tests/run_c_tests.sh [--arch x86_64|aarch64|all] [--self-check] [--cc PATH] [test-name...]
```

* Builds `common.c` and `abi_helper.c` with the host compiler for the arch
  (`cc` / `aarch64-linux-gnu-gcc`), into `tests/out/<arch>/`.
* For each test: compile with `./andoc --target=<arch>-linux-gnu -c -O0
  -o tests/out/<arch>/<t>.o tests/c/<t>.c` (or the host compiler in
  self-check mode), link with the host compiler (`cc -o ... -lm
  -lpthread`; aarch64: `aarch64-linux-gnu-gcc` and run under `qemu-aarch64
  -L /usr/aarch64-linux-gnu`), run with a timeout of 10 s, require exit 0
  and `OK` on the last line.
* Prints `PASS`/`FAIL` per test and a summary; exit status non-zero if any
  test failed. Keeps going after failures. Shows the first 20 lines of
  output of a failing test.

## SIMD intrinsics: `tests/simd/run.sh`

Calls every function of the intrinsic headers with random and special operands
and all allowed immediates, and compares the results with those of gcc's
headers. The list of functions comes from gcc's headers, so none is forgotten.

* `--arch arm64` for `arm_neon.h`, `--windows` for the x86 headers on Windows
  (mingw gcc and Wine).
* `--shim` compiles our x86 headers with gcc: is it the header or andoc?
* `--avx` tests the headers from AVX to F16C, which only work with `--shim`
  until andoc has vectors of 32 bytes. `<immintrin.h>` does not include them yet.

The x86 headers are written in `tools/x86/`; `tools/gen_x86.py` makes those in
`include/` from them.

`tests/bench/simd/run.sh` compares seven loops at `-O2` with gcc.
