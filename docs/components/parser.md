# Component: types and parser

Files: `src/type.c`, `src/parse.c`, `tests/unit/test_parse.c`.

Interface: the `parse.c` and `type.c` sections of `src/andoc.h` (read the
comments on `Obj`, `Node`, `Type`, `Member`, `NodeKind`, `BuiltinKind`
closely: backends rely on exactly what they say). Read `docs/DESIGN.md`,
`docs/components/preprocessor.md` (for the token stream you receive and the
`__andoc_pragma_*` forms) first.

The parser is a recursive-descent parser for C11 producing a fully typed AST.
After `parse()` returns, every expression `Node` has `ty` set (call
`add_type` as you build nodes), implicit conversions are explicit
`ND_CAST` nodes, and every function's `locals` lists all its local `Obj`s
(parameters included). `parse()` returns all file-scope `Obj`s (functions,
variables, string literals, static locals), each once, in a deterministic
order.

## type.c

* The `ty_*` globals and `init_types()` (call order: driver sets `target`,
  then `init_types()`, then `init_macros()`, then preprocess/parse). Plain
  `char` is a distinct `TY_CHAR` type whose `is_unsigned` follows
  `target.char_is_unsigned`; `ty_schar`/`ty_uchar` are the explicit ones.
* Sizes/alignments (LP64): bool 1, char 1, short 2, int 4, long/llong 8,
  float 4, double 8, long double 16 (align 16), pointer 8, enum 4 (or 8 if
  the parser decides the enum needs 64 bits).
* `va_list_type()`: x86_64: array[1] of struct `{ unsigned gp_offset;
  unsigned fp_offset; void *overflow_arg_area; void *reg_save_area; }`
  (size 24, align 8). aarch64: struct `{ void *__stack; void *__gr_top;
  void *__vr_top; int __gr_offs; int __vr_offs; }` (size 32, align 8).
  Members must have names and offsets so backends can find them by offset.
* `add_type(Node*)`: assign result types per C11 (integer promotions, usual
  arithmetic conversions incl. long double > double > float > ... ; unsigned
  long vs long etc.; pointer arithmetic; comparisons are int; `?:` with
  pointer/null/void* rules and struct types; assignment type is the lhs
  type; `ND_COMMA` rhs type; `ND_MEMBER` the member type; `ND_DEREF` of
  void* is an error, of a function pointer gives the function type; etc.).
* `is_compatible()` per C11 6.2.7 (enough for `_Generic` and
  `__builtin_types_compatible_p`: ignore top-level qualifiers, `long` vs
  `long long` are not compatible, `char` vs `signed char` are not).

## parse.c - language coverage

Everything in C11 except `_Imaginary` and `_Atomic` complex types:

* Declarations: all type specifiers in any order (`long unsigned int`,
  `long long`, `signed`, ...), `typedef`, storage classes (`static extern
  auto register _Thread_local __thread typedef inline _Noreturn`), qualifiers
  (`const volatile restrict _Atomic` and GNU spellings), nullability
  qualifiers (`_Nonnull _Nullable _Null_unspecified __nonnull ...`: accept and
  ignore anywhere a qualifier may appear), `_Alignas(type|expr)`,
  `_Static_assert` (with and without message) at file, block and struct
  member scope, abstract declarators, function pointers, arrays of unknown
  size completed by the initializer, multi-dimensional arrays, VLAs
  (including `sizeof` of a VLA and VLA parameters `int n, int a[n]` and
  `a[*]`), flexible array members, `[static N]` / `[const]` in parameter
  arrays, old-style (K&R) function definitions `int f(a, b) int a; char *b;
  { ... }` (promote params as C89 does), `int f()` meaning "unknown
  params" (is_oldstyle: calls do default argument promotions), `int f(void)`.
* Implicit function declarations (calling an undeclared function): warn
  and declare `extern int name()` (old-style) at file scope.
* Structs and unions: nested, anonymous members (C11 and Microsoft-style
  unnamed struct members), forward declarations, self-reference,
  redeclaration in inner scopes, empty structs (size 0, GNU), bitfields
  (named, unnamed, zero-width) laid out exactly like GCC/Clang on SysV
  x86_64 and AAPCS64 (they agree): a bitfield is placed at the current bit
  position unless it would straddle an aligned unit of its declared type
  (then it moves to the next unit); `packed` disables the straddle rule; a
  zero-width bitfield moves to the next unit of its type; unnamed bitfields
  do not raise the struct's alignment; a bitfield's storage unit (`offset`
  plus `bit_offset`) is described so a backend can load `ty->size` bytes at
  `offset` and shift by `bit_offset` (bit_offset < 8*ty->size; choose
  `offset` = the start of the aligned unit of the declared type containing
  the field). `__attribute__((packed))` on the struct or on members;
  `__attribute__((aligned(n)))` on struct, members, typedefs and variables;
  `#pragma pack` (received as `__andoc_pragma_pack ( args )` at file scope
  or inside a struct body; support `pack(n)`, `pack()`, `pack(push)`,
  `pack(push, n)`, `pack(pop)`; it caps member alignment at n).
  `__attribute__((transparent_union))`: accept and ignore.
* Enums: values may be any integer constant expression; if all fit in int the
  type is int (unsigned int if some value exceeds INT_MAX but fits
  unsigned); otherwise long/unsigned long (size 8). Enumerators referring to
  earlier ones. Trailing comma. Forward-declared enums.
* Initializers: scalars, braces with designators (`.a.b[3] = `, `[2] = `,
  GNU array ranges `[1 ... 5] = x`, GNU old style `a: 1`), nested brace
  elision, strings initializing char/wchar arrays (with and without braces;
  exact-size arrays drop the NUL), compound literals (file scope ones are
  static), unions (first member or designated), flexible array members
  initialized at file scope (GNU: the object grows), `{}` empty initializer.
  Global initializers must be evaluated at compile time into `init_data` +
  `rel` (addresses of globals/functions/string literals + constant offsets,
  `&arr[3]`, `&s.member`, `(char*)&x + 4`, casts of such between pointer
  and long, arithmetic constant expressions including floats, `sizeof`,
  `_Alignof`, `offsetof`, `?:` on constants, string literals). Bitfield
  members in global initializers must be packed into `init_data` bits.
* Expressions: all C operators with correct precedence and associativity,
  compound assignment on bitfields/pointers/floats, `sizeof` (types,
  expressions, VLAs: runtime), `_Alignof`/`__alignof__` (types and
  expressions), casts, compound literals, `_Generic`, comma, GNU `?:` with
  omitted middle operand (`a ?: b`, evaluating `a` once), statement
  expressions `({ ... })`, `&&label`, string literal concatenation (done by
  the tokenizer/parser: adjacent string literals join; mixed prefixes
  follow C11 rules), `__func__`/`__FUNCTION__`/`__PRETTY_FUNCTION__`.
  Integer constant expressions (case labels, array sizes, enums, bitfield
  widths, `_Static_assert`, `#if` is the preprocessor's) are folded in
  `int64_t` with the right signedness and width.
* Statements: everything, including `switch` with `case` ranges (GNU
  `case 1 ... 5:`), `goto`, computed `goto *p`, labels (also labels followed
  directly by `}` or a declaration, as C23/GNU allow), local `__label__`
  declarations, `asm`/`__asm__` statements (see below), `__extension__`
  before anything.
* `__attribute__((...))` (and the `__attribute` spelling) may appear: before
  and after declaration specifiers, after a declarator, after a function's
  parameter list, before a function body, in struct/union/enum definitions
  (after the keyword and after the closing brace), on struct members, on
  enumerators, on labels, on statements (`__attribute__((fallthrough));`)
  and on parameters. Parse every attribute's argument list with balanced
  parentheses (arguments may contain arbitrary expressions and strings, e.g.
  `availability(android,introduced=24)` and `diagnose_if(x < 0, "msg",
  "error")`). Act on: `aligned` (with or without argument: default 16),
  `packed`, `weak`, `alias("t")`, `visibility("default|hidden|internal|protected")`,
  `section("s")`, `constructor` / `constructor(prio)`, `destructor`,
  `used`, `noreturn`, `mode(QI|HI|SI|DI|word|pointer|byte)` (and the
  `__QI__` spellings; changes the integer type), `cleanup(fn)` (error:
  "attribute cleanup is not supported yet"), `vector_size` (error: "vector
  types are not supported", except in a typedef, for structures as in glibc's
  `<link.h>`: an array with the size and alignment of the vector, whose value
  cannot be used). Ignore all others, including unknown ones.
* `__asm__("name")` / `asm("name")` after a declarator sets `Obj.asm_name`
  (glibc and Bionic use this to rename functions).
* `__andoc_pragma_weak ( name )` marks a symbol weak; `( name , target )`
  makes `name` a weak alias of `target`. `__andoc_pragma_visibility ( push ,
  hidden )` / `( pop )` makes declarations in between hidden by default.
* `inline`/`static inline`/`extern inline` functions follow C99 (and
  `__attribute__((gnu_inline))` GNU89) rules for which definition is
  external: C99: `inline` without `extern` in all declarations = inline
  definition only (not emitted as an external symbol; treat it like a
  `static` function for emission); `extern inline` = external definition.
  GNU89 (`gnu_inline` attribute or `__GNUC_GNU_INLINE__` mode): the reverse.
* Function definitions: set `params`, `locals`, `body`, `is_variadic_def`;
  give the function a `__func__` local only if used.

## Builtins

The builtin names in `andoc_builtin_names` (see preprocessor spec; declare
`extern const char *andoc_builtin_names[];`) must all be handled:

* Compile-time: `__builtin_expect(x, y)` and `_with_probability` -> `x`;
  `__builtin_constant_p(x)` -> 1 if `x` is an integer constant expression
  (or a string literal), else 0, without evaluating side effects;
  `__builtin_offsetof(type, member-designator)` (nested members, array
  indexes) -> `unsigned long` constant; `__builtin_types_compatible_p(t1,
  t2)`; `__builtin_choose_expr(c, a, b)`; `__builtin_classify_type`;
  `__builtin_object_size(p, t)` / `__builtin_dynamic_object_size` ->
  `(size_t)-1` for t 0/1, `0` for t 2/3; `__builtin_huge_val*` and
  `__builtin_inf*` -> infinity constants; `__builtin_nan*("")` -> quiet NaN;
  `__atomic_always_lock_free(n, p)` / `__atomic_is_lock_free` /
  `__c11_atomic_is_lock_free` -> 1 for sizes 1,2,4,8.
* Floating classification, lowered to expressions on the (once evaluated,
  via a temporary) argument: `__builtin_isnan(x)` = `x != x`;
  `__builtin_isinf(x)` = `fabs-compare` (`x == inf || x == -inf`);
  `__builtin_isfinite(x)` = `x - x == x - x` (or `!isnan && !isinf`);
  `__builtin_isnormal`; `__builtin_signbit(x)` = sign bit of the
  representation (read it through a temporary, e.g. `*(unsigned long*)&tmp >> 63`
  for double, `>> 31` on the unsigned int for float, top bit of byte 15 for
  long double); `__builtin_isinf_sign`; `__builtin_fpclassify(nan, inf,
  normal, subnormal, zero, x)`; `__builtin_isgreater` etc. (`isunordered`
  = `x != x || y != y`; the ordered comparisons must be false on NaN, which
  plain `>` already is).
* Library calls: `__builtin_fabs/fabsf/fabsl/copysign*/sqrt/sqrtf/memcpy/
  memmove/memset/memcmp/strlen/strcmp/strncmp/strcpy/strchr/abort/exit/
  malloc/free/abs/labs/llabs` -> a normal call to the libc/libm function
  without the `__builtin_` prefix (declare it implicitly with the right
  prototype if it is not declared).
* Nodes: `__builtin_va_start(ap, last)` -> `ND_VA_START` (lhs = address of
  `ap`; ap is a `va_list` lvalue, which on x86_64 is an array: its address is
  the array itself); `__builtin_va_end` -> evaluates `ap`, nothing else;
  `__builtin_va_arg(ap, type)` -> `ND_DEREF(ND_VA_ARG)` where the
  `ND_VA_ARG` node has `ty = pointer_to(type)` and lhs = address of ap
  (for `float` / `char` / `short` arguments the caller promoted them; the
  backend handles that); `__builtin_va_copy(d, s)` -> `ND_VA_COPY`.
  `__builtin_alloca(n)` -> `ND_ALLOCA`. `__builtin_trap` and
  `__builtin_unreachable` -> `ND_BUILTIN`/`BI_TRAP`. `__builtin_clz/ctz/popcount/ffs/parity/clrsb`
  (all `l`/`ll` variants: the operand is cast to unsigned int / unsigned
  long; result int) -> `ND_BUILTIN` with lhs = operand. `__builtin_bswap16/
  32/64` (result unsigned of that size). `__builtin_frame_address(0)` /
  `__builtin_return_address(0)` (void*; non-zero arguments: error).
  `__builtin_prefetch(p, ...)` -> `BI_PREFETCH`, lhs = p.
  Overflow builtins: `__builtin_add_overflow(a, b, res)` -> `ND_BUILTIN`
  `BI_ADD_OVERFLOW`, lhs = a, rhs = b (not converted), `cond` = res
  (pointer; the result type is `*res`), ty = bool. The typed variants
  (`__builtin_sadd_overflow` ...) convert a, b to their fixed types first.
* Atomics: `__atomic_load_n(p, order)` -> `ND_ATOMIC_LOAD` (lhs = p);
  `__atomic_load(p, ret, order)` -> `*ret = __atomic_load_n(p)`;
  `__atomic_store_n(p, v, order)` -> `ND_ATOMIC_STORE` (lhs = p, rhs = v
  converted to `*p`'s type); `__atomic_store(p, vp, order)`;
  `__atomic_exchange_n(p, v, order)` -> `ND_EXCH` (lhs p, rhs v);
  `__atomic_exchange(p, v, ret, o)`; `__atomic_compare_exchange_n(p, expected
  ptr, desired, weak, so, fo)` and `__atomic_compare_exchange(p, e, dp,
  ...)` -> `ND_CAS` (cas_addr = p, cas_old = expected pointer, cas_new =
  desired value), result bool; `__sync_bool_compare_and_swap(p, old, new)`
  -> `ND_CAS` with a temporary holding old (cas_old = &tmp);
  `__sync_val_compare_and_swap(p, old, new)` -> the same, then the value of
  tmp (statement expression); `__atomic_fetch_OP` / `__atomic_OP_fetch` /
  `__sync_fetch_and_OP` / `__sync_OP_and_fetch` -> `ND_ATOMIC_RMW` with
  `atomic_op` and `atomic_fetch_first`; `__sync_lock_test_and_set` ->
  `ND_EXCH`; `__sync_lock_release(p)` -> atomic store 0;
  `__atomic_test_and_set(p)` -> `ND_EXCH` of 1 on a byte, result `!= 0`;
  `__atomic_clear`; `__atomic_thread_fence`, `__atomic_signal_fence`,
  `__sync_synchronize`, `__c11_atomic_thread_fence` -> `ND_FENCE`.
  The `__c11_atomic_*` forms (pointer to `_Atomic T`) map onto the same nodes.
  Memory-order arguments are evaluated and ignored (backends use seq_cst).
  Operand sizes 1, 2, 4, 8 only. Plain operations on `_Atomic` variables
  (`x++`, `x += 1`, `x = y`, reading `x`) need not be atomic beyond a normal
  load/store, except compound assignment and ++/-- which should be lowered
  to `ND_ATOMIC_RMW` (integers) or a CAS loop (floats/pointers may use a
  CAS loop built from AST nodes).

## Inline assembly

`asm [volatile|inline|goto] ( template [: outputs [: inputs [: clobbers
[: labels]]]] )` at statement level -> `ND_ASM` with an `AsmStmt`
(`src/asm_stmt.h`) and the lists `asm_outputs` (variables that receive the
register outputs), `asm_inputs` (values, and addresses of memory operands) and
`asm_labels` (gotos). Assignments before and after it are statements of their
own, in a block. File-scope `asm("...")` goes to the list `top_asms`, see
`assembler.md`.

`register T x asm("r10")` binds the operands made of `x` to the register
(`Obj.asm_reg`); between `asm` statements `x` is an ordinary variable.

## Static inline liveness

Headers define many `static inline` functions; only those reachable from
code that is emitted may be generated. For each function definition record
in `refs` every global function/variable name it references; root = a
function that is not `static` and not a C99 inline definition, or has
`__attribute__((used))`, or is a constructor/destructor; every global
variable definition's initializer references are roots too. After parsing,
mark `is_live` transitively from the roots (functions only; a non-static
function is always live). Backends skip functions with `!is_live`.

## Other rules

* String literals and compound literals at file scope become anonymous
  static globals named `.L..N` (N = counter); static local variables become
  static globals with unique names (`.L<func>.<name>.<N>` style). Both are
  added to the returned list.
* `extern` declarations and declarations of functions without a body are
  added to the returned list (is_definition = false) so the backend knows
  their `asm_name`, `is_weak`, `is_hidden`. Each name appears once in the
  returned list: merge attributes across redeclarations (weak, hidden,
  asm_name, alignment, section, constructor...) into a single `Obj`, and a
  later definition turns the same `Obj` into a definition.
* `find_global(name)` looks a file-scope name up after parsing.
* Tentative definitions: `int x;` (no initializer, no extern) is a
  definition with zero init unless a real definition appears; with
  `opt_fcommon` set (default false), set `is_common` for non-static ones.
* Error messages via `error_tok` with the offending token.
* `-fvisibility=hidden` sets `opt_visibility_hidden`: definitions without an
  explicit visibility attribute become hidden (declarations stay default).
* `ret_buffer`: for every call to a function returning a struct or union,
  allocate a local temporary of that type and point `ret_buffer` at it.
* Struct assignment, struct arguments and struct returns are ordinary
  nodes; the backend lowers them.
* Order of evaluation: C leaves the order of the operands of a binary
  operator open and the back ends differ, but programs rely on what GCC
  does. `operand_order` puts a left operand that calls something (or reads a
  volatile object, or stores before a call on the right) into a temporary
  first; when only the right operand calls something, that one goes first. In
  a compound assignment the right side comes first.
* `value_type` gives a bit-field the type it has in arithmetic: `int` when
  an int holds all its values, whatever the declared type is.

## Tests

`tests/unit/test_parse.c`: preprocess + parse snippets (use the
preprocessor in `src/preprocess.c` and `src/tokenize.c` if they already
compile; if they don't yet, write a minimal local tokenize-only path) and
check the AST: types of expressions, struct layouts (sizes, offsets,
bitfield offsets/bit_offsets — compare with what `gcc` reports for the same
structs; generate expected values by compiling a small program with gcc
that prints `offsetof`/`sizeof`), constant folding, global initializer bytes
and relocations, enum sizes, builtin lowering, liveness. Also parse the
preprocessed real headers: `<stdio.h> <stdlib.h> <string.h> <math.h>
<pthread.h> <unistd.h> <sys/stat.h> <signal.h> <stdatomic.h>` and
`<Python.h>` from `/usr/include/python3.13`, with include paths
`/usr/include/x86_64-linux-gnu`, `/usr/include` and gcc's own include
directory (`gcc -print-file-name=include`) — these must parse without
errors (the target is x86_64 Linux for these tests).
Build: `cc -std=c11 -Isrc -o /tmp/test_parse tests/unit/test_parse.c src/type.c src/parse.c src/tokenize.c src/preprocess.c src/util.c src/target.c src/obj.c`
(a stub for `codegen_*` is not needed as long as you don't link
`codegen_common.c`).
