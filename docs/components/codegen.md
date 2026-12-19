# Component: code generators

Files:
* x86_64: `src/codegen_x86_64.c`, `tests/unit/test_x86_64_enc.c`
* aarch64: `src/codegen_arm64.c`, `tests/unit/test_arm64_enc.c`

Interface: `codegen_x86_64(Obj *prog, ObjFile *out)` /
`codegen_arm64(Obj *prog, ObjFile *out)` in `src/andoc.h`, plus the helpers
in `src/codegen_common.c` (`obj_symbol_name`, `emit_global_data`,
`data_reloc_type`). Read `docs/DESIGN.md`, `src/andoc.h` (especially the
comments on `Obj`, `Node`, `NodeKind`, `BuiltinKind`, `Type`, `Member`, and
the `obj.c` section), `src/obj.c`, `src/codegen_common.c` and
`docs/components/parser.md` (what the AST you receive looks like) first.

The parser is being written at the same time as you; you cannot run
end-to-end tests until it exists. Write the backend against the AST
contract, test your instruction encoder now (below), and keep the code
straightforward so it is easy to debug later.

## Overall structure

1. For every `Obj` in `prog` that `is_function && is_definition && is_live`:
   assign frame offsets to `locals` (`Obj.offset`, negative from the frame
   pointer, honouring each local's `align`, which may exceed 16), set
   `stack_size`, then emit the function into `.text` (section flags
   `SECF_ALLOC|SECF_EXEC`, align 16, or the function's `section`
   attribute). Define its symbol with `obj_define(sym, text, start, size,
   ST_FUNC)` and the binding rules of `codegen_common.c` (static -> local,
   weak, hidden/protected visibility). If `alias_target` is set, skip the
   function (`emit_global_data` handles aliases).
2. Then call `emit_global_data(prog, out)` (it handles every variable,
   `.init_array`/`.fini_array` and aliases; do not emit variables yourself).

Code generation is a simple stack machine (no register allocation needed):
an expression's value is left in the primary register — integers and
pointers in `rax` / `x0`, `float`/`double` in `xmm0` / `d0` (`s0`),
`long double` in `xmm0` / `q0` (IEEE binary128, see below), structs/unions
as an address in `rax` / `x0` — and intermediate values are pushed on the
stack (keep a push depth counter so calls can align the stack to 16
bytes). Statements leave nothing on the stack.

Machine code is written directly into the `.text` `ByteBuf` with small
encoder functions (one per instruction form). Local labels (`goto`
targets, `break`/`continue` labels, case labels, if/else and loop
labels) are resolved per function: record (label, offset) definitions and
(label, patch-site, kind) uses, and patch after the function is done. Use
the `unique_label` / `brk_label` / `cont_label` strings from the AST as the
keys; make up your own for internal labels. `ND_LABEL_VAL` (`&&label`) is
the address of a label in the current function: compute it PC-relative
(x86_64 `lea label(%rip)`; aarch64 `adr`), no relocation needed.
`ND_GOTO_EXPR` jumps to the computed address.

Symbol references always go through relocations on `ObjSymbol`s obtained
with `obj_symbol(out, obj_symbol_name(var))` (string literals and static
locals have names too). For anything whose address is needed:

* "local binding" = the `Obj` is a definition in this file and is static, or
  hidden/protected, or its name starts with `.L`. Use PC-relative
  addressing: x86_64 `lea sym(%rip), %rax` with `R_X86_64_PC32`, addend
  -4; aarch64 `adrp x0, sym` (`R_AARCH64_ADR_PREL_PG_HI21`) + `add x0, x0,
  :lo12:sym` (`R_AARCH64_ADD_ABS_LO12_NC`).
* otherwise load the address from the GOT: x86_64 `mov
  sym@GOTPCREL(%rip), %rax` (`R_X86_64_REX_GOTPCRELX`, addend -4); aarch64
  `adrp x0, :got:sym` (`R_AARCH64_ADR_GOT_PAGE`) + `ldr x0, [x0,
  :got_lo12:sym]` (`R_AARCH64_LD64_GOT_LO12_NC`).
* Direct calls to a named function: x86_64 `call sym` with
  `R_X86_64_PLT32`, addend -4; aarch64 `bl sym` with `R_AARCH64_CALL26`.
  Calls through pointers: compute the address, `call *%r11` / `blr x16`.
* Thread-local variables (`is_tls`): general-dynamic model.
  x86_64: the exact 16-byte sequence `data16 lea sym@tlsgd(%rip), %rdi;
  data16 data16 rex.W call __tls_get_addr@PLT` (bytes `66 48 8d 3d
  <R_X86_64_TLSGD sym-4> 66 66 48 e8 <R_X86_64_PLT32 __tls_get_addr-4>`),
  result address in rax (save/restore any live caller-saved registers you
  care about — with the stack machine, nothing else is live except what is
  already pushed). aarch64: TLS descriptor sequence
  `adrp x0, :tlsdesc:sym` (`R_AARCH64_TLSDESC_ADR_PAGE21`);
  `ldr x1, [x0, :tlsdesc_lo12:sym]` (`R_AARCH64_TLSDESC_LD64_LO12`);
  `add x0, x0, :tlsdesc_lo12:sym` (`R_AARCH64_TLSDESC_ADD_LO12`);
  `blr x1` (`R_AARCH64_TLSDESC_CALL`); then `mrs x1, tpidr_el0; add x0,
  x0, x1`. The descriptor call preserves all registers except x0 and x1
  (and the flags), so nothing needs saving except x30 (LR) — which the
  prologue already saved.
* Emulated TLS (Android before API 29) is not done here: by the time codegen
  runs, the parser has rewritten the variables (see "Emulated TLS" below).
  Codegen sees ordinary calls to `__emutls_get_address` and ordinary data
  objects `__emutls_v.<name>` / `__emutls_t.<name>`, with no TLS relocations.

## Emulated TLS (Android, API < 29)

Done in `src/parse.c`, not in codegen. `use_emutls()` is true when `target.os
== OS_ANDROID && target.api_level < 29` (Bionic's dynamic linker has no ELF
TLS before API 29). Then:

* Every use of a `__thread` variable is parsed as `*(T *)
  __emutls_get_address(&__emutls_v.<name>)` (`emutls_ref`, called from
  `new_var_node`). The call is an ordinary call to an external function.
* `lower_emutls` (run after liveness in `parse()`) turns each thread-local
  object into its control block `__emutls_v.<name>`: four 8-byte words `{
  size, align, 0, &__emutls_t.<name> or 0 }`, 8-aligned, keeping the
  variable's linkage and visibility. A definition with a non-zero initializer
  gets a local template `__emutls_t.<name>` holding the initial bytes; an
  all-zero initializer leaves the template pointer 0.
* `runtime/emutls.c` provides `__emutls_get_address` (compiled only under
  `__ANDROID__`). It uses the same control-block layout as compiler-rt's
  emutls, so objects from andoc and from the NDK's clang interoperate.

## ABI (must match GCC/Clang exactly: our code calls libc and libpython and is called by them)

### x86_64 SysV

* Integer/pointer args: rdi rsi rdx rcx r8 r9; FP args: xmm0-7; the rest on
  the stack in 8-byte slots (16 for long double/16-byte-aligned structs),
  right-to-left push order means arg N+1 is above arg N. Return: rax(/rdx),
  xmm0(/xmm1).
* Variadic calls: `al` = number of vector registers used (upper bound ok).
* Structs/unions: classify each eightbyte (INTEGER if any non-float
  member byte is in it, SSE if only float/double), size > 16 -> MEMORY
  (passed by copying onto the stack; returned via hidden pointer in rdi,
  returned in rax). If a struct of <= 16 bytes doesn't fit in the remaining
  registers, the whole struct goes on the stack. Unaligned/packed members
  that straddle an eightbyte -> MEMORY. Struct return in regs: copy rax/rdx
  or xmm0/xmm1 (mixed INTEGER/SSE combinations!) into `ret_buffer`.
* Over-aligned stack arguments (`stack_slot_align`, `place_on_stack`): a
  MEMORY-class or non-fitting argument is placed at a multiple of its type
  alignment, the full alignment including `aligned()` on the type, with a
  minimum of 8 (`long double`: 16). This is not capped at 16. When some
  stack-passed argument needs more than 16, the caller saves rsp in the call's
  spill slot (`n->var`), ands rsp down to that alignment before pushing the
  arguments, and reloads rsp after the call (`gen_funcall`, `realign`). A call
  is only given that slot when `call_needs_realign` finds an aggregate aligned
  above 16 among its arguments.
* Over-aligned locals (`is_overaligned`: a frame local, `offset < 0`, with
  alignment above 16) and VLAs keep a pointer in their frame slot.
  The object lives in a region reserved with `align - 1` spare bytes, so
  `local_lea` loads its address from that slot instead of computing `rbp +
  offset`. Every address of such a local must go through `local_lea`.
* `va_arg` of a type with alignment above 8 rounds the overflow-area pointer up
  to the type's alignment (`t->align`), as GCC does, before the value's address
  is produced.
* `long double` (binary128, see "long double" below): SSE class, passed and
  returned in an xmm register (like `__float128`), memory slot 16-aligned.
  This is the rule on every x86_64 target, Linux included (see "long double"
  below).
* Callee-saved: rbx rbp r12-r15. Prologue `push rbp; mov rsp, rbp; sub
  $N, rsp`.
* Variadic functions (`is_variadic_def`): reserve a 176-byte register save
  area in the frame (6 GPRs then 8 xmm regs at 16-byte stride), store all
  arg registers there in the prologue (xmm stores may be guarded by `test
  al, al`). `va_start` fills the va_list: gp_offset = 8 * named GP regs,
  fp_offset = 48 + 16 * named FP regs, overflow_arg_area = rbp+16 + stack
  bytes used by named args, reg_save_area = the save area. `va_arg` follows
  the psABI algorithm (including structs that take two registers, mixed
  int/sse, and long double/large structs from the overflow area); it yields
  the *address* of the argument (copy two-register structs into a temporary
  first — allocate per-node temps when laying out the frame).

### aarch64 AAPCS64

* Integer/pointer args x0-x7, FP/SIMD args v0-v7, then the stack (8-byte
  slots, 16-byte alignment for 16-byte-aligned types). Return x0/x1, v0-v3.
* Indirect result: x8 holds the address for structs > 16 bytes (not an
  argument register!).
* Composites (structs/unions/arrays inside): HFA (1-4 members, all the
  same float/double/long double type, recursively) -> consecutive v regs
  (each member in its own register) if enough remain, otherwise stack and no
  more v regs (NSRN = 8). Other composites > 16 bytes: copied to a temp,
  passed by reference (pointer in a GPR or on the stack). Composites <= 16
  bytes: in 1 or 2 GPRs (16-byte-aligned ones start at an even register),
  or entirely on the stack if they don't fit (NGRN = 8 afterwards).
* `long double` = binary128 in a q register (v0-v7), 16-byte stack slots.
* Argument alignment (`arg_align`): a composite's alignment is the largest
  alignment of its members (an array's element alignment; a scalar's own
  alignment). An `aligned()` attribute on the composite itself does not raise
  it, as GCC and Clang agree. Stack-passed composites then start on a 16-byte
  boundary if `arg_align >= 16` and on an 8-byte boundary otherwise
  (`classify_arg`, the NSAA rounding). Unlike x86_64, the stack alignment is
  therefore capped at 16 and never follows a type alignment of 32 or more.
  Register-passed composites of 16 bytes or less with `arg_align >= 16` start
  at an even GP register (NGRN rounded up).
* HFA (`hfa_scan`, `hfa_count`): the scalar leaves are float (4), double (8) or
  `long double` (16, quad precision). An HFA has at most 4 leaves, all of one
  kind, and its size must equal leaves x kind. Padding from `aligned()` makes
  it not an HFA: `struct { double d; } aligned(32)` is passed by reference, as
  GCC does. An HFA that does not fit in the v registers goes on the stack
  whole, and NSRN is then set to 8.
* Over-aligned locals (align above 16) get `alloc_frame` extra room, and
  `frame_addr` rounds the address up at run time (`mov ip1, -align; and`).
  Every address of such a local must go through `obj_frame_addr` /
  `frame_addr`, never `x29 + offset` directly.
* `alloca` (`ND_ALLOCA`): the size is rounded up to 16 and subtracted from sp;
  the result is `mov x0, sp`. In a function with dynamic storage the sp after
  the allocation is saved too (see "Jumps out of VLA scopes").
* Callee-saved: x19-x28, x29 (FP), x30 (LR), d8-d15. Prologue `stp x29,
  x30, [sp, #-16]!; mov x29, sp; sub sp, sp, #N` (N may exceed 4095:
  handle large immediates everywhere — offsets, frame sizes, constants
  via movz/movk sequences).
* Variadic functions: save x0-x7 (64 bytes, __gr_top points after them) and
  q0-q7 (128 bytes, __vr_top after them) in the frame. `va_start`:
  __stack = first stack-passed variadic arg address (x29 + 16 + named stack
  bytes), __gr_top, __vr_top, __gr_offs = -(8 - named GP regs) * 8,
  __vr_offs = -(8 - named FP regs) * 16. `va_arg` follows the AAPCS64
  algorithm (GP types, FP/HFA types — HFA members are 16 bytes apart in the
  save area and must be gathered into a temporary — by-reference large
  composites, and the stack fallback).
* char is unsigned; plain `char` loads zero-extend (check `ty->is_unsigned`
  for every integer type rather than the kind).

## long double

* Format: andoc uses IEEE binary128 for `long double` on aarch64 (Linux and
  Android) and on Android x86_64. On x86_64 Linux, `target.long_double_is_quad`
  is false (`src/target.c`), so the predefined `__LDBL_*` macros describe the
  x87 80-bit format. The x86_64 backend still computes and passes
  `long double` as binary128 through the soft-float helpers, and the parser
  emits binary128 static data for it (`parse.c`, the
  `target.arch == ARCH_X86_64` test). x86_64 Linux `long double` is therefore
  not gcc-compatible. This is a known limitation of that host: do not write
  ABI tests that depend on the x87 layout there.
* Soft-float helpers: `runtime/softfp_tf.c` (binary128 `__addtf3` and the rest
  of the list in the checklist). The file is compiled only where
  `__LDBL_MANT_DIG__ == 113`, so it is empty in an x86_64 Linux build.
  `make rt` builds it with andoc for both `aarch64-linux-android24` and
  `x86_64-linux-android24` into `lib/<arch>/libandoc_rt.a`, which the driver
  links.
* Shared binary128 core: `src/softfp128.h` holds the bit-level arithmetic
  (`tf_addsub`, `tf_mul`, `tf_div`, rounding). `runtime/softfp_tf.c` wraps it
  in the libgcc ABI, and the parser uses it to fold constants. On aarch64,
  static initializers of `float`, `double` and `long double` are folded in
  binary128 (`eval_quad` in `parse.c`), so `static long double g = 1.0L / 3.0L`
  carries the 113-bit value gcc emits. Known gaps: decimal literals are still
  converted by the host `strtold`, and constexpr variables and FP comparisons
  inside constant expressions still use host precision. On x86_64 the folder
  is unchanged and still host precision, so its static `long double` values
  are not gcc-exact for non-dyadic results.
* Codegen: `ND_CAST` to and from `long double` calls the `__*tf*` helpers,
  `ND_ADD` etc. call `__addtf3` and the other arithmetic helpers, and
  comparisons call `__eqtf2`-style helpers. Values stay in xmm0/xmm1 (x86_64)
  or q0/q1 (aarch64).

## Lowering checklist (both backends)

* Loads/stores of every scalar size, with sign/zero extension by
  `ty->is_unsigned`; struct/union/array values are addresses; struct
  copy/assignment with memcpy-style loops (inline byte/8-byte copies).
* `ND_CAST` between all integer sizes and signedness, bool (`!= 0`),
  pointers, float/double/long double in every direction, including
  unsigned 64-bit <-> floating (x86_64 has no direct instruction: use the
  usual halving trick / test-sign sequences).
* Integer arithmetic for 32- and 64-bit with correct signedness (`div` vs
  `idiv`, `sar` vs `shr`; aarch64 `sdiv`/`udiv` + `msub` for `%`), shift
  counts, comparisons (signed/unsigned/float; NaN makes `==`, `<`, `<=`
  false and `!=` true).
* Float arithmetic (`addss/addsd`..., `fadd s/d`...), negation (flip the
  sign bit), comparisons.
* `long double` (binary128): call the soft-float routines `__addtf3
  __subtf3 __multf3 __divtf3 __negtf2(not in libgcc: flip the sign bit
  yourself) __eqtf2 __netf2 __lttf2 __letf2 __gttf2 __getf2 __unordtf2
  __extendsftf2 __extenddftf2 __trunctfsf2 __trunctfdf2 __fixtfsi
  __fixtfdi __fixunstfsi __fixunstfdi __floatsitf __floatditf
  __floatunsitf __floatunditf` (normal calls through the PLT; values in
  xmm0/xmm1 or q0/q1). Comparisons return int (<0, 0, >0 / non-zero for
  unordered: use libgcc's conventions).
* Bitfields: load the storage unit (`member->ty->size` bytes at
  `offset`), shift/mask by `bit_offset`/`bit_width`, sign-extend for signed
  fields; stores read-modify-write the unit. The value of an assignment
  to a bitfield is the truncated value.
* Packed bitfields that overhang their storage unit (`bf_overhangs`:
  `bit_offset + bit_width > 8 * ty->size`, e.g. `unsigned b:30` at bit 4) are
  accessed byte by byte over exactly `bf_span` bytes, `(bit_offset + bit_width
  + 7) / 8`, which can exceed `sizeof(type)`. A load gathers the span into a
  64-bit value (least significant byte first; a ninth byte, if any, supplies
  the top bits) and then shifts out `bit_offset`. A store read-modify-writes
  each byte with a constant mask: the field bits that byte holds, and the
  value bit that lands on its bit 0. Fields that do not overhang keep the
  single-unit path. x86_64: `gen_bitfield_load` / `gen_bitfield_assign`;
  aarch64: `load_bitfield` / `store_bitfield`.
* `ND_FUNCALL` with any mix of args (structs by value both ways, variadic,
  calls through function pointers, `func_ty->is_oldstyle` calls with
  default promotions already applied by the parser), the callee's return in
  `ret_buffer` for structs, `_Bool`/`char`/`short` returns: the callee
  extends (we must extend values we return; we must not rely on callers'
  extension of args beyond 32 bits... extend args to 32 bits anyway).
* `ND_RETURN` of structs (copy into the hidden result pointer you saved in
  the prologue, or load into registers per classification).
* `ND_SWITCH` (compare chain, case ranges with begin..end), `ND_FOR`,
  `ND_DO`, `ND_IF`, `ND_COND`, `ND_LOGAND/LOGOR`, `ND_COMMA`,
  `ND_STMT_EXPR` (value of the last expression statement), `ND_MEMZERO`.
* VLAs and `ND_ALLOCA`: adjust the stack pointer at run time (16-byte
  aligned), keep it below everything pushed; `Obj.alloca_bottom` is not set
  by the parser, so keep your own record of the allocation base if you need
  one. Restore sp to the frame base on return (`mov rbp, rsp`... / `mov sp,
  x29`).
* Jumps out of VLA/alloca scopes: C11 6.2.4 keeps a VLA's storage until its
  scope ends, so a `goto` out of such a scope must restore sp. This applies
  only to functions with dynamic storage (`uses_dynamic_stack`: any VLA or
  `__builtin_alloca`). Each block, loop and switch saves sp on entry and
  restores it on exit and at its break/continue targets. Each label records
  the sp level just after the innermost live VLA/alloca allocated before it in
  lexical order (or the function's base level). Then every `goto` and every
  `&&label` value goes through a per-label stub that reloads sp from that level
  and jumps to the label. Computed gotos (`ND_GOTO_EXPR`) jump to the stub
  address too. Other functions are unchanged. x86_64: `label_stub` and
  `emit_label_stubs`, with the saved rsp in an rbp-relative spill slot. aarch64:
  `jump_target` and `emit_label_stubs`, with `Label.sp_slot` set at each label
  (the stubs are emitted after the epilogue).
* `ND_CAS` (x86_64 `lock cmpxchg`; aarch64 `ldaxr/stlxr` loop or LSE
  `casal` — use the LL/SC loop, it works on every ARMv8.0 CPU), `ND_EXCH`
  (`xchg` / loop), `ND_ATOMIC_RMW` (`lock xadd` for add/sub-fetch-first,
  CAS loop for and/or/xor/nand; aarch64 ll/sc loops), atomic load/store
  (x86_64 plain mov + `mfence` after seq_cst stores, or `xchg`; aarch64
  `ldar`/`stlr`), `ND_FENCE` (`mfence` / `dmb ish`). Sizes 1, 2, 4, 8.
* `ND_BUILTIN`: BI_TRAP (`ud2` / `brk #1000`), BI_CLZ/CTZ/POPCOUNT/FFS/
  PARITY/CLRSB (x86_64: `bsr`/`bsf` with zero handling, popcount via a
  bit-twiddling sequence or `popcnt`? — do NOT use `popcnt`/`lzcnt`/`tzcnt`:
  they need CPU features; aarch64: `clz`, `rbit`+`clz`, popcount with
  `cnt`/`addv` on a vector register or bit-twiddling), BSWAP (`bswap` /
  `rev`, `rev16`), FRAME_ADDRESS (rbp / x29), RETURN_ADDRESS ([rbp+8] /
  x30 saved slot), overflow builtins (compute in 64 bits with flags /
  checks, convert to the result type, compare round-trip; must be correct
  for every signedness/width combination of operands and result),
  PREFETCH (evaluate the operand, emit nothing).
* `ND_ASM`: an empty template (or only whitespace / `#` comment) compiles to
  nothing (it is a compiler barrier). The templates `"nop"`, `"pause"`
  (x86_64; aarch64 use `yield`), `"yield"`, `"isb"`, `"dmb ish"`,
  `"mfence"`, `"lfence"`, `"sfence"` with no operands emit the instruction.
  Anything else: `error_tok(node->tok, "inline assembly is not supported")`.

## Encoder tests

`tests/unit/test_x86_64_enc.c` / `tests/unit/test_arm64_enc.c`: the encoder
is static inside your codegen file, so the test `#include`s
`../../src/codegen_xxx.c` directly (guard any `main`-conflicting code) and
calls the encoder functions to produce a buffer for a list of
instructions; it writes the buffer and a `.s` file with the same
instructions to `/tmp`, assembles the `.s` with `as` (x86_64:
`as --64`; aarch64: `aarch64-linux-gnu-as`) and compares the bytes
(`objcopy -O binary -j .text`). Cover every instruction form the codegen
uses, with low and high registers (r8-r15 / x8-x30, xmm8-15 / v8-v31),
negative/large displacements and immediates.

Build your file alone with `cc -std=c11 -Wall -Wno-switch -Isrc -c
src/codegen_xxx.c -o /tmp/cg.o` and the test with
`cc -std=c11 -Isrc -o /tmp/t tests/unit/test_xxx_enc.c src/util.c src/obj.c src/target.c`
plus a small stub file of your own (`tests/unit/cg_stubs_x86_64.c` or
`tests/unit/cg_stubs_arm64.c`) for parser/type symbols you reference
(`ty_*`, `find_global`, `get_input_files`...). Link `src/codegen_common.c`
too if you call its helpers.
