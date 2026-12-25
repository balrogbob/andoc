# Vector types and intrinsics

What `<emmintrin.h>`, `<arm_neon.h>` and programs with
`__attribute__((vector_size(n)))` need, in C and in C++.

## Goals

* The intrinsics of SSE to SSE4.2, AES, PCLMUL, SHA and CRC32 on x86_64, and
  of Advanced SIMD (with the crypto, CRC, dot product, FP16 conversion
  extensions) on arm64. AVX, AVX2, FMA and F16C come after them: nothing here
  may stand in their way (`IRT_V256`, 32-byte alignment, `vzeroupper`).
* One mechanism for all of them, not a builtin for each.
* Including a header costs little: under 5 ms for `<emmintrin.h>`, under 15 ms
  for `<arm_neon.h>` when nothing of them is used.
* At -O1 and above, code as good as that of gcc -O2: vectors stay in registers,
  across blocks and loops, and loads fold into instructions (x86).

## The type

`TY_VECTOR`: `base` is the type of an element, `size` is 8 or 16 (later 32 and
64), `align` is the size unless a typedef says less (`__m128i_u`) and
`array_len` is the number of elements. Made by `vector_size(n)`,
`neon_vector_type(n)` and `ext_vector_type(n)`. Types with the same base and
length are the same type, except those with a name of their own in the ABI (NEON:
`int8x16_t` is mangled as `__Int8x16_t`, `poly8_t` is a type of its own).
`may_alias` counts for accesses through a pointer to such a type.

`neon_vector_type(n)` gives a type its name for the ABI, from the element and the
number: `__Int8x16_t` for `signed char`, `__Uint8x16_t`, `__Float32x4_t`, ...;
`neon_polyvector_type(n)` gives `__Poly8x16_t`. Any other name (half precision, say, whose
element type andoc does not have) comes from `andoc_vector_name("__Float16x4_t")`
beside `vector_size`. Implicit conversions between two vector types of the same size
are allowed when both have integer elements (Clang's default) or the elements are the same.

GNU's operations on them: `+ - * / % & | ^ ~ << >>`, unary `-`, comparisons
(the result is a vector of signed integers, 0 or -1), a scalar operand that is spread out,
`?:` with a vector condition (C++), `[]` (also as an lvalue), initializers with braces, casts
between vectors of one size (the bits stay), and to and from integers of the same size,
`__builtin_shuffle`, `__builtin_shufflevector`, `__builtin_convertvector`.
Vectors are passed, returned, assigned and stored whole. Constant vectors are allowed as
initializers of static objects.

ABI: x86_64: class SSE, SSEUP (one xmm register; 8 bytes: one xmm register too);
aapcs64: a short vector, in a v register, also as a member of a homogeneous
vector aggregate (`uint8x16x4_t`: four v registers). Windows x64: `__m128` by
reference as an argument, in xmm0 as a result. Variadic arguments and `va_arg`
work. Itanium names: `Dv4_f`, and `13__Int8x16_t` for NEON's (GCC and Clang agree).

## Instructions

    __builtin_andoc_insn(type, "paddsb %2, %0", a, b)

is an expression of type `type`: the result of one instruction (or a few) with
these operands. It is a pure function of its operands: the optimizer may
remove it, move it out of loops and merge equal ones. `%0` is the result, `%1`, `%2`, ... are the operands, with the
modifiers that `asm` statements have (`%w1`, `%k1`, `%q2`, `%s0`, ...).
The operands are vectors, `float`/`double` (fp registers), integers (general
registers) or integer constants, which are written into the text as `asm` does with
an `i` operand, `$` on x86 included. Where an argument is constant at -O0 only because a macro gave it,
the header has a macro.

* The text may hold several instructions, separated by `;`. The flags of x86 always
  count as clobbered.
* If the text has no `%1`, operand 1 has the register of the result, whatever its class
  (two-address instructions of x86, `tbx` and `mla` on arm64). No other operand has
  that register then, unless it is the same value as operand 1.
* arm64: an operand that the text names as `%2.h[...]` is in v0 to v15, the only registers
  the instructions with one lane of 16 bits can name there.
* Without that tie the result may share its register with an operand if the text is a
  single instruction, and never does if there are several.
* x86: a text that begins with `{m}` lets the last vector operand be in memory. All 16
  bytes are read, at an aligned address: only loads known to be aligned fold.
  `{m2}`, `{m4}` and `{m8}` say that the instruction reads so many bytes
  (`pmovzxbw`, `addss`, `cvtdq2pd`) and needs no alignment: any load of at least that size folds.
  `{mu}` is for those that read 16 bytes at any address (`pcmpistrm`, all of AVX).
* Fixed registers (`pblendvb` uses xmm0, `pcmpestri` rax, rdx and rcx) and flags
  results: these few stay `asm` statements in the header.
* An operand or a result can be a structure of one to four vectors
  (`uint8x16x4_t`). It is in consecutive registers, which `%S1`, `%T1`, `%U1` and
  `%V1` name, as in GCC (`%1` is the first one too):
  `"tbl %0.16b, {%S1.16b - %V1.16b}, %2.16b"`.
* Loads and stores are ordinary accesses in C (`*(__m128i_u *)p`), so that alias
  analysis sees them. Instructions that load or store in another way (`ld2`-`ld4`,
  `st2`-`st4`, their lane forms, `maskmovdqu`) have builtins of their own:

      __builtin_andoc_load_insn(type, "ld2 {%S0.16b, %T0.16b}, %1", *(T *)p, ...)
      __builtin_andoc_store_insn("st2 {%S1.16b, %T1.16b}, %0", *(T *)p, value, ...)

  The first operand after the text is an lvalue, whose memory (all `sizeof(T)`
  bytes of it) is read or written; it is written as an address, `[x9]` or
  `(%rsi)`. Everything else is as above. The memory may be any object: such an
  access is not subject to type-based alias analysis. If the text of a load has
  no `%2`, operand 2 has the register of the result (lane loads).

An instruction is assembled once for each combination of text and registers,
into a table of bytes; the emitter copies them (`asm_insn_bytes`). In the
IR it is `IR_INSN`: dst, a list of operands, and the text. The direct back
ends load the operands into fixed registers, copy the bytes and push the
result.

What the IR has an operation for is written with GNU's operators in the
headers (`_mm_add_epi32` is `(__m128i)((__v4su)a + (__v4su)b)`), so that constant
folding and the peepholes see it. `IR_VBIN` therefore gets lanes of 8 and 16 bits.

## The headers

Functions are `static __inline __attribute__((always_inline, artificial))`, macros
where an argument must be constant. To keep the cost of including them low, the body of a `static inline`
function in a system header is not parsed until the function is used: the
tokens between the braces are skipped and kept (C; C++ does so for members already).
`postpone_body` and `parse_lazy_bodies` in parse.c do it: the bodies are parsed at the
end of the file, those that something refers to. An error in an unused body is not
found, which is why it is done only for the system directories. The gain is small
where the preprocessor has most of the work: 2.5 % of the instructions for `<Python.h>`.

For `<arm_neon.h>` that is not enough: the prototypes of its 4700 functions alone
cost 13 ms in C and 16 ms in C++. They are in a table, `arm_neon.tab`, which
`#pragma andoc table` names; the preprocessor adds only the definitions that the
program uses (docs/components/preprocessor.md). This costs about 1.5 ms. Another
header of andoc can use the pragma in the same way. Bodies in a table may be
skipped like any others.

Predefined macros say what may be used without asking: `__SSE__`, `__SSE2__`,
`__SSE2_MATH__`, `__MMX__` on x86_64, and what Android's ABI promises (SSE3, SSSE3, SSE4.1,
SSE4.2, POPCNT) for that target; `__ARM_NEON`, `__ARM_FP`, `__ARM_FEATURE_*` on arm64.
`-msse4.2`, `-mavx2`, `-march=...` define more. Every function of a header
is there without them, as in Clang: `__attribute__((target("...")))` only sets what
the assembler takes for granted, that is nothing, and never stops inlining.

## Tests

* `tests/c`, `tests/cxx/cases`: types, operators, conversions, names.
* `tests/abi`: vectors and aggregates of them, with gcc's objects.
* `tests/simd/run.sh`: every intrinsic with random and special operands,
  compared with gcc's (and Clang's) result, at -O0 and -O2; arm64 under qemu.
  It is made by a script from the headers, so that no function is forgotten.
* `tests/bench/simd`: speed of a few real loops against gcc -O2; `count.py`
  counts the instructions that they execute on arm64, where qemu's time says little.
* PyPI: rapidfuzz, xxhash, numpy with its SIMD on, pandas.
