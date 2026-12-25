# Vector types and intrinsics

What `<emmintrin.h>`, `<arm_neon.h>` and programs with
`__attribute__((vector_size(n)))` need, in C and in C++.

## Goals

* The intrinsics of SSE to SSE4.2, AES, PCLMUL, SHA and CRC32 on x86_64, and
  of Advanced SIMD (with the crypto, CRC, dot product, FP16 conversion
  extensions) on arm64, and AVX, AVX2, FMA and F16C for the functions that ask for them.
* One mechanism for all of them, not a builtin for each.
* Including a header costs little: under 5 ms for `<emmintrin.h>`, under 15 ms
  for `<arm_neon.h>` when nothing of them is used.
* At -O1 and above, code as good as that of gcc -O2: vectors stay in registers,
  across blocks and loops, and loads fold into instructions (x86).

## The type

`TY_VECTOR`: `base` is the type of an element, `size` is 8, 16 or 32
(x86_64 with AVX), `align` is the size unless a typedef says less (`__m128i_u`) and
`array_len` is the number of elements. Made by `vector_size(n)`,
`neon_vector_type(n)` and `ext_vector_type(n)`. Types with the same base and
length are the same type, except those with a name of their own in the ABI (NEON:
`int8x16_t` is mangled as `__Int8x16_t`, `poly8_t` is a type of its own).
`may_alias` counts for accesses through a pointer to such a type.

`neon_vector_type(n)` gives a type its name for the ABI, from the element and the
number: `__Int8x16_t` for `signed char`, `__Uint8x16_t`, `__Float32x4_t`, ...;
`neon_polyvector_type(n)` gives `__Poly8x16_t`. Any other name comes from
`andoc_vector_name("...")` beside `vector_size`. Implicit conversions between two vector types of the same size
are allowed when both have integer elements (Clang's default) or the elements are the same.

GNU's operations on them: `+ - * / % & | ^ ~ << >>`, unary `-`, comparisons
(the result is a vector of signed integers, 0 or -1), a scalar operand that is spread out,
`?:` with a vector condition (C++), `[]` (also as an lvalue), initializers with braces, casts
between vectors of one size (the bits stay), and to and from integers of the same size,
`__builtin_shuffle`, `__builtin_shufflevector`, `__builtin_convertvector`. Elements may
have 16 bytes (`__int128`, for `poly128_t`): one element, moved as a whole.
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

GNU's operators become the same instructions: at the end of the file `lower_vectors`
(`src/vector.c`) rewrites everything except whole values (variables, loads, stores,
calls) into `ND_INSN`. So the back ends know one kind of node, `IR_VBIN` stays with
the vectorizer, and there is one place that says how a machine multiplies bytes.

* Operations with a constant result are computed; zero, all ones and splats have their
  short forms, other constants are loaded from read-only data.
* A constant operand is written into the text of the instruction (a shift by 3). In C++
  this includes `const` variables with a constant value.
* An operand of a small integer type is promoted, as in a call.
* A lane that is loaded and used as element 0 is one instruction (`movd`, `movq`, `movss`,
  `ldr s0`).
* The alternatives of `?:` and `if` with a constant condition are dropped before the
  instructions in them are assembled: a macro may contain forms that its
  constant argument does not allow.

In the IR, `IR_INSN` is seen by constant propagation, common subexpressions, loop
invariants and the peepholes in `src/ir_insn.c`, which also folds loads into operands.
Lists of vectors (`%S1` to `%V1`) get consecutive registers together
(`find_reg_lists` in `src/ir_regalloc.c`), which saves the moves around `ld4` and
`tbl`. After the other passes, `src/ir_vecloop.c` removes counters that loops with
vectors do not need and chooses addresses that arm64 can express. All of this is
done only in functions that have vectors: the code of others does not change.

At `-O2`, `src/ir_fma.c` turns `a * b + c`, scalar or vector, into one fused instruction where
the machine has it: always on arm64, with `-mfma` or the attribute on x86_64. As with gcc,
that is `-ffp-contract=fast`, the default in the GNU modes and in C++; `-std=c11` and the like,
`-ffp-contract=off` and `=on` turn it off. It follows gcc: a product is fused only if all its
uses are additions and subtractions in the same block, so that it need not be computed
as well, and of two products in a sum the first one is.

`asm` statements take vectors too: `x`, `v` and `w` operands of 8 and 16 bytes,
and on arm64 structures of two to four vectors, named `%S0` to `%V0`.

### Known differences to gcc

* A fused multiply-add rounds a sum of products differently, and which product is fused
  depends on what the compiler has merged and moved before. So the last bits can differ from
  gcc's with `-ffp-contract=fast`, though the rules are the same (see below). On x86_64
  `-(a * b) + c` with vectors is not fused.
* Without AVX a type of 32 bytes can be declared, but using a value of it is an error. gcc
  makes two halves of it.

## AVX

The processor's features belong to the function (`Obj.isa`): those of the command line, with what
`#pragma GCC target`, `push_options`, `pop_options` and `__attribute__((target("avx2,fma")))` change.
`src/isa.c` knows the names and the macros; the pragma changes the macros too. `opt_isa` is
the set of the function in work, in every pass that looks at it.

* The functions of `<immintrin.h>` are always declared, each with the attribute for what it needs.
  Using one in a function without the feature is an error, as in gcc, since it could not be inlined
  (`check_isa` in parse.c). The inliner takes a callee only if its features are a subset of
  the caller's. The error is given for functions that are emitted, not for unused ones.
* `IRT_V256` is a value of 32 bytes in a ymm register. Vectors of integers that
  AVX without AVX2 has no instructions for are computed in halves (`by_halves` in vector.c).
* In a function with AVX every vector and floating-point instruction has the VEX
  encoding: mixing the two kinds costs time if the upper halves are not zero.
  `src/vex.c` has the encoder, and `insn_vex` makes the text with three operands from
  the SSE text, so vector.c and the headers write most instructions once.
* `vzeroupper` stands before a call without ymm arguments and before a return without a
  ymm result, if a ymm register may have been written since the last one. The IR
  emitter finds that by data flow (`find_upper`), the direct back end asks only
  whether the function has such values at all. No ymm register keeps its value over a call.
* Frames: the ABI aligns the stack to 16 bytes. A function that has variables of 32 bytes in
  memory aligns `rsp` itself and keeps the old one in the frame, which the unwind table describes with
  a `DW_CFA_def_cfa_expression`. Spill slots are not aligned; `vmovups` costs the same
  unless it crosses a cache line. `alloca` gives 32 bytes in such functions, as in gcc.
* ABI: `__m256`, and a structure or union that is one, is passed in ymm0 to ymm7 and returned in ymm0
  (class SSE, 3 x SSEUP); variable arguments go on the stack. Windows: by reference, and the
  result in ymm0 as with Clang and MSVC (gcc for mingw returns it in memory).
* `_mm_cmp_ps` and its kin are SSE instructions for the predicates 0 to 7, as in gcc 14.

Not there: AVX-512 (its types and functions are not declared, `__AVX512F__` is never defined,
`-march=x86-64-v4` counts as v3, and a function with `target("avx512f")` is an error if
it is used), `target_clones` (ignored: there is one version, for the features of the file),
C++ functions that differ only in their target, loop vectorization with 32 bytes.
`__attribute__((ifunc))` works in objects, but andoc's own linker does not link them.

## Half precision

`_Float16` (both machines), `__fp16` and `__bf16` (arm64) are `TY_HALF`; `Type.half` says
which. The rules are gcc's: `__fp16` becomes `float` in every operation and `double`
after `...`; `_Float16` stays what it is; `__bf16` is only stored and moved. The names are
`DF16_`, `Dh` and `u6__bf16`.

`lower_halfs` (`src/half.c`), which runs before `lower_vectors` and only if a file has
such a type, removes them from expressions. A value is then a `float` whose low
16 bits are the half and whose other bits mean nothing. That is where the ABIs
pass it (`h0`, `xmm0`), and no back end needs a register class for it. Only members, elements
and variables whose address is used keep the type, for the classification of
structures (`struct { __fp16 a, b; }` is a homogeneous aggregate).

* Every operation is done in `float` and rounded: this is the correctly rounded result
  of `+ - * /`. gcc keeps the `float` between the operations of one expression unless
  `-fexcess-precision=16` is given; andoc behaves as with that option.
* arm64 converts with `fcvt`; x86_64 calls `__extendhfsf2`, `__truncsfhf2`, `__truncdfhf2` and
  `__truncxfhf2` in `runtime/half.c`, which have libgcc's names and ABI. F16C is not used.
* Vectors of halves are storage: elements, initializers, shuffles and copies work,
  arithmetic is an error. `arm_neon.h` has the functions for it.
* Not there: complex `_Float16`, `<math.h>`'s functions for it (`sqrtf16`).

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
`-msse4.2`, `-march=...`, `-mcpu=...` define more (`src/isa.c`), the same as with gcc.
The options also let the operators use newer instructions (`pmulld`). The functions up to SSE4.2, AES,
PCLMUL and SHA can be used without them, which gcc does not allow; those of AVX and later cannot.

`__builtin_cpu_supports`, `__builtin_cpu_is` and `__builtin_cpu_init` ask the processor
(`src/cpu_builtin.c`, `runtime/cpu.c`).

## Tests

* `tests/c`, `tests/cxx/cases`: types, operators, conversions, names.
* `tests/abi`: vectors and aggregates of them, with gcc's objects.
* `tests/simd/run.sh`: every intrinsic with random and special operands,
  compared with gcc's (and Clang's) result, at -O0 and -O2; arm64 under qemu.
  It is made by a script from the headers, so that no function is forgotten.
  `--avx` tests AVX, AVX2, FMA and F16C, if the processor has them.
* `tests/fuzz/vec.sh COUNT SEED`: random functions with many live vectors, calls between
  them, loops, `asm` and instructions, compared with gcc on both machines at -O0 and
  -O2. `tests/simd` calls one function at a time and so does not test the registers.
* `tests/bench/simd`: speed of a few real loops against gcc -O2; `count.py`
  counts the instructions that they execute on arm64, where qemu's time says little.
* PyPI: rapidfuzz, xxhash, numpy with its SIMD on, pandas.
