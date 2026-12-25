# Component: tokenizer and preprocessor

Files: `src/tokenize.c`, `src/preprocess.c`, `tests/unit/test_pp.c`.

Interface: the `tokenize.c` and `preprocess.c` sections of `src/andoc.h`.
Read `docs/DESIGN.md` and `src/andoc.h` first.

## tokenize.c

* `tokenize(File *)` turns source into a `Token` list ending with `TK_EOF`.
  Set `loc`, `len`, `file`, `filename`, `line_no`, `at_bol`, `has_space`.
* Before tokenizing, `tokenize_file` / `tokenize_buffer` must: skip a UTF-8
  BOM, turn `\r\n` and lone `\r` into `\n`, remove backslash-newline line
  continuations (keeping line numbers right: count removed newlines and add
  them back after the logical line), make sure the buffer ends with `\n`.
  `tokenize_file` registers the file in the list returned by
  `get_input_files()` (NULL-terminated array) and gives each file a number.
  It returns NULL if the file cannot be read.
* Comments `//` and `/* */` count as whitespace (`has_space`).
* Identifiers: `[A-Za-z_$]` then `[A-Za-z0-9_$]`, plus UTF-8 multibyte
  characters (accept any byte >= 0x80 as an identifier character).
* Punctuators: all C11 ones, longest match first: `<<=` `>>=` `...` `==` `!=`
  `<=` `>=` `->` `+=` `-=` `*=` `/=` `++` `--` `%=` `&=` `|=` `^=` `&&` `||`
  `<<` `>>` `##` and single characters. Digraphs `<:` `:>` `<%` `%>` `%:` `%:%:`
  map to their normal spelling.
* Preprocessing numbers (`TK_PP_NUM`): a digit, or `.` followed by a digit,
  then any of `[A-Za-z0-9_.]`, and `e+ e- E+ E- p+ p- P+ P-`.
* String literals with prefixes `u8`, `u`, `U`, `L`; char literals with the
  same prefixes. Escapes: `\a \b \f \n \r \t \v \e \\ \' \" \? \0..\777
  \xHH... \uXXXX \UXXXXXXXX`. Narrow strings are `char[]`; `u8` is `char[]`
  (UTF-8); `u` is `unsigned short[]` (UTF-16, encode non-BMP as surrogate
  pairs); `U` is `unsigned int[]` (UTF-32); `L` is `wchar_t[]`, where wchar_t
  is `ty_uint` on aarch64 and `ty_int` on x86_64. Non-ASCII source bytes
  inside `u`/`U`/`L` strings are UTF-8 decoded first. A char literal `'ab'`
  (multi-char) has GCC's value (`'a' << 8 | 'b'`), type int; a plain char
  literal is `int` with the value of a `char` (sign-extended when char is
  signed for the target, i.e. `'\xff'` is -1 on x86_64, 255 on aarch64).
  `tok->str` holds the decoded bytes (in the element size) followed by a
  terminating zero element; `tok->ty` is the array type.
* `convert_pp_tokens`: identifiers that are keywords become `TK_KEYWORD`
  (list below); `TK_PP_NUM` become `TK_NUM` with C11 typing rules:
  * Integers: decimal, `0x`, `0b` (GNU), octal; suffixes `u`, `l`, `ll`, `ul`,
    `lu`, `ull`, `llu` in any case. Unsuffixed decimal: int, long. Unsuffixed
    hex/octal/binary: int, unsigned int, long, unsigned long. `ll` uses
    `ty_llong`/`ty_ullong`. Values that don't fit in 64 bits: error.
  * Floats: decimal and hex floats (`0x1.8p3`); suffix `f`/`F` -> float,
    `l`/`L` -> long double, none -> double. Use `strtold` (store in `fval`).
  * Anything else is an error ("invalid numeric constant").
* Keywords (TK_KEYWORD): `return if else for while int sizeof char struct
  union short long void typedef _Bool bool enum static goto break continue
  switch case default extern _Alignof _Alignas alignof alignas do signed
  unsigned const volatile auto register restrict __restrict __restrict__
  _Noreturn noreturn float double typeof __typeof __typeof__ typeof_unqual
  asm __asm __asm__ _Thread_local thread_local __thread _Atomic __attribute__
  __attribute _Static_assert static_assert inline __inline __inline__
  __signed __signed__ __const __const__ __volatile __volatile__ __extension__
  _Generic __alignof __alignof__ __label__ __int128 _Complex __complex__
  __builtin_va_list __builtin_offsetof __builtin_types_compatible_p
  __builtin_choose_expr _Nonnull _Nullable _Null_unspecified __nonnull
  __nullable __null_unspecified nullptr true false`.
  (`bool true false nullptr alignas alignof static_assert thread_local noreturn`
  are only keywords in C23; treat them as keywords anyway only when they are
  not #defined as macros — since convert_pp_tokens runs after macro
  expansion, a `#define bool _Bool` from <stdbool.h> already took effect.)

## preprocess.c

A complete C11 preprocessor with the GNU and Clang extensions real headers use.

Directives: `#include "..."`, `#include <...>`, `#include MACRO`,
`#include_next`, `#import` (like include + once), `#define` (object-like,
function-like, variadic with `...`/`__VA_ARGS__`, GNU named variadic
`args...`), `#undef`, `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`,
`#elifndef`, `#else`, `#endif`, `#line N "file"` and GNU line markers
`# N "file" flags`, `#error`, `#warning` (print, continue), `#pragma`,
`#ident`/`#sccs` (ignore), null directive `#`. Unknown directives in skipped
groups are ignored; in active groups they are an error.

Macro expansion: Prosser's algorithm with hidesets (or equivalent) so that
recursion stops correctly; `#` stringizing (with correct escaping and
whitespace collapsing), `##` pasting (re-tokenize the result; pasting that
produces an invalid token is an error), placemarkers for empty arguments,
GNU comma swallowing `, ## __VA_ARGS__` when the variadic argument is empty
or absent, C23/GNU `__VA_OPT__(...)`, calling a variadic macro with no
variadic argument at all (`F(a)` for `#define F(x, ...)`), function-like macro
names not followed by `(` are not expanded, arguments are fully macro-expanded
before substitution except next to `#`/`##`.

`#if` expressions: full integer constant expressions in `intmax_t` /
`uintmax_t` arithmetic (with C's usual signed/unsigned rules, `?:`, comma,
character constants), `defined X` and `defined(X)`, identifiers left after
expansion are 0, `true`/`false` are 1/0. Function-like operators:

* `__has_include("x")`, `__has_include(<x>)`, `__has_include_next(...)`
  (also when the argument comes from a macro).
* `__has_builtin(name)`: 1 for every builtin in the list below.
* `__has_attribute(name)` (list below), `__has_c_attribute(name)` (always 0:
  we don't parse `[[...]]` attributes yet), `__has_declspec_attribute` (0),
  `__has_cpp_attribute` (0),
  `__has_feature(name)` and `__has_extension(name)`: 1 for `c_alignas`,
  `c_alignof`, `c_atomic`, `c_generic_selections`, `c_static_assert`,
  `c_thread_local` and `nullability`; everything else 0.
* `__is_identifier(x)` 1 unless x is a keyword. `__building_module(x)` 0.
* `__has_warning("...")` 0.

`__has_attribute` returns 1 for: `aligned packed unused used weak alias
visibility section constructor destructor noreturn always_inline noinline
cold hot format format_arg nonnull pure const malloc warn_unused_result
deprecated unavailable availability diagnose_if nothrow returns_twice
sentinel may_alias mode cleanup transparent_union fallthrough
no_sanitize no_sanitize_address no_stack_protector noclone weakref
externally_visible gnu_inline artificial alloc_size alloc_align assume_aligned
error warning leaf noipa optimize target`. Others 0. (The parser accepts and
ignores most of them; `overloadable`, `enable_if` and `vector_size` must
return 0 so headers don't use them.)

Builtins for `__has_builtin` (shared with the parser): `__builtin_expect
__builtin_expect_with_probability __builtin_unreachable __builtin_trap
__builtin_constant_p __builtin_offsetof __builtin_types_compatible_p
__builtin_choose_expr __builtin_va_start __builtin_va_end __builtin_va_arg
__builtin_va_copy __builtin_va_list __builtin_alloca __builtin_assume_aligned
__builtin_clz __builtin_clzl __builtin_clzll __builtin_ctz __builtin_ctzl
__builtin_ctzll __builtin_popcount __builtin_popcountl __builtin_popcountll
__builtin_ffs __builtin_ffsl __builtin_ffsll __builtin_parity
__builtin_parityl __builtin_parityll __builtin_clrsb __builtin_clrsbl
__builtin_clrsbll __builtin_bswap16 __builtin_bswap32 __builtin_bswap64
__builtin_add_overflow __builtin_sub_overflow __builtin_mul_overflow
__builtin_sadd_overflow __builtin_saddl_overflow __builtin_saddll_overflow
__builtin_uadd_overflow __builtin_uaddl_overflow __builtin_uaddll_overflow
__builtin_ssub_overflow __builtin_ssubl_overflow __builtin_ssubll_overflow
__builtin_usub_overflow __builtin_usubl_overflow __builtin_usubll_overflow
__builtin_smul_overflow __builtin_smull_overflow __builtin_smulll_overflow
__builtin_umul_overflow __builtin_umull_overflow __builtin_umulll_overflow
__builtin_huge_val __builtin_huge_valf __builtin_huge_vall __builtin_inf
__builtin_inff __builtin_infl __builtin_nan __builtin_nanf __builtin_nanl
__builtin_isnan __builtin_isinf __builtin_isfinite __builtin_isnormal
__builtin_signbit __builtin_isinf_sign __builtin_fpclassify
__builtin_isgreater __builtin_isgreaterequal __builtin_isless
__builtin_islessequal __builtin_islessgreater __builtin_isunordered
__builtin_fabs __builtin_fabsf __builtin_fabsl __builtin_copysign
__builtin_copysignf __builtin_copysignl __builtin_sqrt __builtin_sqrtf
__builtin_memcpy __builtin_memmove __builtin_memset __builtin_memcmp
__builtin_strlen __builtin_strcmp __builtin_strncmp __builtin_strcpy
__builtin_strchr __builtin_abort __builtin_exit __builtin_malloc
__builtin_free __builtin_abs __builtin_labs __builtin_llabs
__builtin_object_size __builtin_dynamic_object_size __builtin_frame_address
__builtin_return_address __builtin_prefetch __builtin_classify_type
__atomic_load_n __atomic_load __atomic_store_n __atomic_store
__atomic_exchange_n __atomic_exchange __atomic_compare_exchange_n
__atomic_compare_exchange __atomic_fetch_add __atomic_fetch_sub
__atomic_fetch_and __atomic_fetch_or __atomic_fetch_xor __atomic_fetch_nand
__atomic_add_fetch __atomic_sub_fetch __atomic_and_fetch __atomic_or_fetch
__atomic_xor_fetch __atomic_nand_fetch __atomic_thread_fence
__atomic_signal_fence __atomic_always_lock_free __atomic_is_lock_free
__atomic_test_and_set __atomic_clear __sync_synchronize
__sync_fetch_and_add __sync_fetch_and_sub __sync_fetch_and_and
__sync_fetch_and_or __sync_fetch_and_xor __sync_add_and_fetch
__sync_sub_and_fetch __sync_and_and_fetch __sync_or_and_fetch
__sync_xor_and_fetch __sync_bool_compare_and_swap
__sync_val_compare_and_swap __sync_lock_test_and_set __sync_lock_release
__c11_atomic_init __c11_atomic_load __c11_atomic_store
__c11_atomic_exchange __c11_atomic_compare_exchange_strong
__c11_atomic_compare_exchange_weak __c11_atomic_fetch_add
__c11_atomic_fetch_sub __c11_atomic_fetch_and __c11_atomic_fetch_or
__c11_atomic_fetch_xor __c11_atomic_thread_fence __c11_atomic_signal_fence
__c11_atomic_is_lock_free`.
Put this list in a non-static array `const char *andoc_builtin_names[]`
(NULL-terminated) in preprocess.c, declared `extern` by the parser.

Pragmas:
* `#pragma once`; also detect the classic include-guard pattern
  (`#ifndef X / #define X ... #endif` covering the whole file) and skip
  re-reading such files when X is still defined.
* `#pragma push_macro("X")` / `#pragma pop_macro("X")`.
* `#pragma GCC system_header`, `#pragma GCC diagnostic ...`,
  `#pragma clang ...`, `#pragma GCC visibility ...`, `#pragma GCC
  poison/dependency/warning/error` (warning/error: print), `#pragma STDC ...`,
  `#pragma message(...)` (print), unknown pragmas: ignore.
* `#pragma pack(...)` (any arguments) becomes the tokens
  `__andoc_pragma_pack ( <same argument tokens> )` in the output stream and
  `#pragma weak NAME` / `#pragma weak NAME = TARGET` becomes
  `__andoc_pragma_weak ( NAME )` / `__andoc_pragma_weak ( NAME , TARGET )`;
  the parser handles both. `#pragma GCC visibility push(hidden)` /
  `pop` become `__andoc_pragma_visibility ( push , hidden )` /
  `__andoc_pragma_visibility ( pop )`.
* `#pragma andoc table "file"`: a table of definitions, for a header with thousands
  of functions such as `<arm_neon.h>`. Only andoc's own headers (in `include/` of the
  resource directory) can use it; elsewhere it means nothing. The file lies next to
  the header and has one definition to a line, with its name in front:

      vadd_s8 static __inline int8x8_t vadd_s8(int8x8_t a, int8x8_t b) { ... }
      #vshl_n_s8(a, n) __builtin_andoc_insn(...)

  a function and a macro. The pragma only notes the names. A macro is defined when
  its name is first looked up (`#ifdef` too). A function whose name comes out of the
  preprocessor is inserted where the pragma was, after the functions it uses, so
  the parser sees an ordinary header with just what is used. If the name is
  a member or a local variable of the program, the function is there in vain and
  does no harm. In a function from a table, macros of the program are not expanded
  unless their name begins with `_`: they were defined after the header, or at least are not
  meant for it. A line may use names of any other line, and of tables read before.
  A declaration must come before the pragma, and the types that the functions
  use. Every table is a dependency (`-M`), and a message about a function
  names the table and its line.
* The `_Pragma("...")` operator (including when produced by a macro
  expansion) behaves exactly like the `#pragma` directive, and `__pragma`
  is not supported.

Dynamic macros: `__FILE__`, `__FILE_NAME__` (basename), `__BASE_FILE__`,
`__LINE__`, `__COUNTER__`, `__INCLUDE_LEVEL__`, `__DATE__`, `__TIME__`,
`__TIMESTAMP__` (honour `SOURCE_DATE_EPOCH` for date/time).

Include search: `"..."` searches the including file's directory, then
`quote_include_paths`, then `include_paths`, then `system_include_paths`.
`<...>` skips the first two. `#include_next` continues the search after the
directory where the current file was found (track the index of the path
entry each file came from). Absolute paths are used directly. Record every
opened file in `included_files` (once each).

`init_macros()` defines the predefined macros for the global `target`
(see `src/target.c`). Define them by building a string of `#define` lines
and preprocessing it, or with `define_macro`. Required:

```
__STDC__ 1   __STDC_VERSION__ 201112L   __STDC_HOSTED__ 1
__STDC_UTF_16__ 1   __STDC_UTF_32__ 1   __STDC_IEC_559__ 1
__STDC_NO_COMPLEX__, __STDC_NO_VLA__ (not defined: we have both)
__andoc__ 1   __VERSION__ "AndoC 0.1.0 (Clang-compatible)"
__GNUC__ 4   __GNUC_MINOR__ 2   __GNUC_PATCHLEVEL__ 1   __GNUC_STDC_INLINE__ 1
__NO_INLINE__ 1   __ELF__ 1   __unix 1   __unix__ 1   __linux 1   __linux__ 1
__gnu_linux__ 1 (Linux only)
__LP64__ 1   _LP64 1   __CHAR_BIT__ 8
__SIZEOF_SHORT__ 2 __SIZEOF_INT__ 4 __SIZEOF_LONG__ 8 __SIZEOF_LONG_LONG__ 8
__SIZEOF_POINTER__ 8 __SIZEOF_FLOAT__ 4 __SIZEOF_DOUBLE__ 8
__SIZEOF_LONG_DOUBLE__ 16 __SIZEOF_SIZE_T__ 8 __SIZEOF_PTRDIFF_T__ 8
__SIZEOF_WCHAR_T__ 4 __SIZEOF_WINT_T__ 4
__BYTE_ORDER__ __ORDER_LITTLE_ENDIAN__  __ORDER_LITTLE_ENDIAN__ 1234
__ORDER_BIG_ENDIAN__ 4321  __ORDER_PDP_ENDIAN__ 3412  __LITTLE_ENDIAN__ 1
__SIZE_TYPE__ unsigned long   __PTRDIFF_TYPE__ long   __INTPTR_TYPE__ long
__UINTPTR_TYPE__ unsigned long   __INTMAX_TYPE__ long
__UINTMAX_TYPE__ unsigned long   __WCHAR_TYPE__ (int on x86_64, unsigned int on aarch64)
__WINT_TYPE__ (Android: int; Linux: unsigned int)
__CHAR16_TYPE__ unsigned short   __CHAR32_TYPE__ unsigned int
__INT8_TYPE__ signed char  __INT16_TYPE__ short  __INT32_TYPE__ int
__INT64_TYPE__ long  __UINT8_TYPE__ unsigned char  __UINT16_TYPE__ unsigned short
__UINT32_TYPE__ unsigned int  __UINT64_TYPE__ unsigned long
__INT_LEAST{8,16,32,64}_TYPE__, __UINT_LEAST..._TYPE__, __INT_FAST..._TYPE__,
__UINT_FAST..._TYPE__ (fast8 = char, fast16/32/64 = long on both, as glibc/Bionic LP64)
__SCHAR_MAX__ 127  __SHRT_MAX__ 32767  __INT_MAX__ 2147483647
__LONG_MAX__ 9223372036854775807L  __LONG_LONG_MAX__ 9223372036854775807LL
__WCHAR_MAX__ / __WCHAR_MIN__ (per wchar_t signedness)  __WINT_MAX__ __WINT_MIN__
__SIZE_MAX__ 18446744073709551615UL  __PTRDIFF_MAX__ 9223372036854775807L
__INTMAX_MAX__ 9223372036854775807L  __UINTMAX_MAX__ 18446744073709551615UL
__INTPTR_MAX__ 9223372036854775807L  __UINTPTR_MAX__ 18446744073709551615UL
__INT8_MAX__ ... __UINT64_MAX__, __INT_LEAST*_MAX__, __INT_FAST*_MAX__,
__SCHAR_WIDTH__ 8 __SHRT_WIDTH__ 16 __INT_WIDTH__ 32 __LONG_WIDTH__ 64
__LLONG_WIDTH__ 64 __PTRDIFF_WIDTH__ 64 __SIZE_WIDTH__ 64 __INTPTR_WIDTH__ 64
__INTMAX_WIDTH__ 64 __WCHAR_WIDTH__ 32 __WINT_WIDTH__ 32
__INT8_C(c) c  __INT16_C(c) c  __INT32_C(c) c  __INT64_C(c) c ## L
__UINT8_C(c) c  __UINT16_C(c) c  __UINT32_C(c) c ## U  __UINT64_C(c) c ## UL
__INTMAX_C(c) c ## L  __UINTMAX_C(c) c ## UL
__FLT_* __DBL_* __LDBL_* (MANT_DIG, DIG, DECIMAL_DIG, EPSILON, MAX, MIN,
  DENORM_MIN, MAX_EXP, MIN_EXP, MAX_10_EXP, MIN_10_EXP, HAS_INFINITY,
  HAS_QUIET_NAN, HAS_DENORM) with the IEEE single/double values, and for
  long double the binary128 values when target.long_double_is_quad,
  otherwise x87 80-bit values.  __FLT_EVAL_METHOD__ 0  __FLT_RADIX__ 2
  __DECIMAL_DIG__ (same as __LDBL_DECIMAL_DIG__)
__BIGGEST_ALIGNMENT__ 16   __USER_LABEL_PREFIX__ (empty)  __REGISTER_PREFIX__ (empty)
__PIC__ 2  __pic__ 2   __FINITE_MATH_ONLY__ 0
__ATOMIC_RELAXED 0 __ATOMIC_CONSUME 1 __ATOMIC_ACQUIRE 2 __ATOMIC_RELEASE 3
__ATOMIC_ACQ_REL 4 __ATOMIC_SEQ_CST 5
__GCC_ATOMIC_{BOOL,CHAR,CHAR16_T,CHAR32_T,WCHAR_T,SHORT,INT,LONG,LLONG,POINTER}_LOCK_FREE 2
__GCC_ATOMIC_TEST_AND_SET_TRUEVAL 1
__GCC_HAVE_SYNC_COMPARE_AND_SWAP_1 1 (_2 _4 _8 too)
__GCC_IEC_559 2
x86_64: __x86_64 1 __x86_64__ 1 __amd64 1 __amd64__ 1 __SSE__? NO (don't
  define SSE/MMX macros: we don't support the intrinsics headers)
aarch64: __aarch64__ 1 __AARCH64EL__ 1 __ARM_64BIT_STATE 1 __ARM_ARCH 8
  __ARM_ARCH_8A 1 __ARM_ARCH_PROFILE 'A' __ARM_PCS_AAPCS64 1 __ARM_FP 14
  __ARM_FP16_FORMAT_IEEE 1 __CHAR_UNSIGNED__ 1 __WCHAR_UNSIGNED__ 1
  (no __ARM_NEON: we don't support the intrinsics)
Android only: __ANDROID__ 1  __ANDROID_API__ <api> __ANDROID_MIN_SDK_VERSION__ <api>
  __BIONIC__ is defined by the headers themselves, don't define it.
  __clang__ 1  __clang_major__ 17  __clang_minor__ 0  __clang_patchlevel__ 0
  __clang_version__ "17.0.0 (AndoC)"   (Bionic's headers assume Clang)
Linux only: _GNU_SOURCE is NOT predefined.
```

Also: `__restrict_arr` nothing (glibc defines it), `__has_include` etc. must
work with `#ifdef __has_include` (treat them as defined macros).

`print_tokens(FILE*, Tok*)`: write tokens as text for `-E`: a newline when
`at_bol`, a space when `has_space`, and GNU line markers (`# 12 "file.h"`)
whenever the file changes or the line jumps by more than ~8.

## Tests

`tests/unit/test_pp.c` links with all of `src/` except `main.c`; it calls
`target_set_host_default(&target)`, `init_types()`... note `type.c` is being
written by another agent at the same time, so for your test build use a tiny
stub file `tests/unit/pp_stubs.c` (yours) that defines `ty_int`, `ty_uint`,
`ty_long`, `ty_ulong`, `ty_llong`, `ty_ullong`, `ty_float`, `ty_double`,
`ty_ldouble`, `ty_char`, `ty_uchar`, `ty_ushort`, `array_of()`, and anything
else you reference from type.c, and build the test with:
`cc -std=c11 -Isrc -o /tmp/test_pp tests/unit/test_pp.c tests/unit/pp_stubs.c src/tokenize.c src/preprocess.c src/util.c src/target.c`.
The test preprocesses snippets (via `tokenize_buffer` + `preprocess`) and
compares the spelling of the resulting tokens. Cover at least: object and
function macros, nested and recursive expansion (the C standard's examples
in 6.10.3.5), `#`/`##`, variadics with `__VA_OPT__` and `, ## __VA_ARGS__`,
`#if` arithmetic with unsigned rules, `defined`, `__has_include`,
`__has_builtin`, `#include` with a temp file and `#include_next`,
`#pragma once`, `push_macro/pop_macro`, `_Pragma` from a macro, `#pragma pack`
rewriting, numeric literal typing (`convert_pp_tokens`), string literal
prefixes and escapes, line continuation and CRLF.
Also preprocess the real system headers as a smoke test:
`#include <stdio.h> <stdlib.h> <string.h> <math.h> <errno.h> <stdint.h>
<limits.h> <pthread.h> <sys/types.h> <sys/stat.h> <unistd.h> <signal.h>`
with `include_paths` = `/usr/include/x86_64-linux-gnu`, `/usr/include`, plus
gcc's own include dir (`gcc -print-file-name=include`) — it must succeed
without errors. And `/usr/include/python3.13/Python.h` (add
`/usr/include/python3.13` to the path).
