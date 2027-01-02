# AndoC design

AndoC is a C compiler, written from scratch in C, that runs on Android (and
Linux) and builds Python extension modules and wheels for Android's two 64-bit
ABIs: `arm64-v8a` (aarch64) and `x86_64`. It is driven the way setuptools
drives `gcc`/`clang`, so `pip` can build packages from source on the device.

## Goals

* C11 plus the GNU/Clang extensions that system headers (Bionic, glibc), the
  CPython 3.13 headers and common extension modules rely on.
* Direct machine-code generation: no external assembler or linker needed.
* Position-independent code and ELF shared objects that Android's dynamic
  linker accepts (no text relocations, `DT_HASH` + `DT_GNU_HASH`, 16 KiB-page
  compatible segment alignment, `PT_GNU_STACK`, `PT_GNU_RELRO`).
* A gcc-compatible command-line driver: `andoc` (cc), `andoc -shared`, `andoc ld`,
  `andoc ar`.

## Pipeline

```
source --tokenize.c--> tokens --preprocess.c--> tokens --parse.c/type.c--> typed AST (Obj list)
  |
  +-- -O0 ------------------------------------------------> codegen_{x86_64,arm64}.c --+
  |                                                                                    |
  +-- -O1 and up: ir_compile_module (ir.c)                                             |
        ir_build.c          AST -> IR; NULL for unsupported functions ----------------+
        ir_tail_recursion, ir_inline        module level, bottom-up, on copies
        ir_optimize_early                   scalar cleanup of each callee
        ir_optimize                         rounds of propagation, folding, DCE, LICM,
                                            redundant loads; IV strength reduction;
                                            division by constants; loop rotation;
                                            outer-loop and inner-loop vectorizers
        ir_complex.c                        complex arguments and results
        ir_regalloc.c                       webs, loop splitting, linear scan
        ir_emit_{x86_64,arm64}.c            declined -> codegen_*.c (old backend) --+
                                                                                    |
ObjFile <-------------------------------------------------------------------------- +
  --elf_write.c--> foo.o
foo.o ... libfoo.a ... libc.so --elf_read.c--> ObjFiles/SharedLibs --link.c--> foo.so
```

All shared data structures and interfaces of the front end and the direct
backends are in `src/andoc.h`. The optimizing backend has its own interface in
`src/ir.h`. Each `.c` file is one module; module-private helpers are `static`.

| Module | Responsibility |
| --- | --- |
| `util.c` | strings, `ByteBuf`, `HashMap`, diagnostics |
| `target.c` | target triple parsing, per-target properties |
| `tokenize.c` | source to tokens, string/char/number literals |
| `preprocess.c` | full C preprocessor with GNU/Clang extensions, predefined macros |
| `type.c` | types, `add_type`, usual arithmetic conversions |
| `parse.c` | recursive-descent parser, constant folding, initializers, builtins |
| `bitint.c`, `complex.c`, `half.c` | rewrite `_BitInt`, complex and 2-byte floating arithmetic into what the backends know |
| `vector.c` | vector types: operators, builtins, constants; rewrites them into instructions, see `docs/SIMD.md` |
| `vex.c` | VEX encodings of vector and floating-point instructions, for functions with AVX |
| `insn.c` | `__builtin_andoc_insn`: texts of instructions, assembled once for each choice of registers |
| `cpu_builtin.c`, `isa.c` | builtins about the processor; `-march`, `-m...` and their macros |
| `codegen_common.c` | backend dispatch (`ANDOC_OPT_LEVEL`), global data emission |
| `codegen_x86_64.c` | SysV AMD64 code generation straight to machine code (-O0, fallback) |
| `codegen_arm64.c` | AAPCS64 code generation straight to machine code (-O0, fallback) |
| `ir.h`, `ir.c` | IR definition; IR helpers, CFG, verifier, printer; per-module driver |
| `ir_build.c` | AST to IR; decides which functions the IR takes |
| `ir_inline.c` | tail-recursion elimination and inlining |
| `ir_carry.c` | keeps a stored value in a register for the next iteration |
| `ir_shrink.c` | puts the prologue only on the ways that need a frame |
| `ir_sroa.c` | splits frame slots of structures into vregs |
| `ir_opt.c` | scalar optimizer, LICM, IV strength reduction, division lowering, loop rotation |
| `ir_vec.c` | inner-loop and outer-loop vectorizers |
| `ir_insn.c` | instructions of the program's own vectors: peepholes, loads as operands |
| `ir_fma.c` | fused multiply-add (`-ffp-contract=fast`) |
| `ir_vecloop.c` | counters and addresses of loops with such vectors |
| `asm_stmt.c` | `asm` statements: constraints, registers, templates, code of the direct back ends |
| `ir_asm.c` | `asm` statements in the IR |
| `ir_complex.c` | complex arguments and results as the ABI passes them |
| `ir_regalloc.c` | liveness, webs, loop splitting, linear-scan register allocation |
| `ir_emit_x86_64.c`, `ir_emit_arm64.c` | allocated IR to machine code |
| `obj.c` | in-memory object file model |
| `asm.h`, `asm.c` | assembler: statements, macros, expressions, sections, layout; see `docs/components/assembler.md` |
| `asm_x86_64.c` | its x86_64 instructions |
| `elf_write.c` | `ObjFile` to ELF64 relocatable object |
| `elf_read.c` | ELF relocatable/shared object and `ar` archive reading |
| `link.c` | static linker: shared objects and PIE executables |
| `asm_arm64.c`, `asm_arm64_insns.h`, `asm_arm64_sys.h` | the assembler's A64 instructions, see `docs/components/assembler_arm64.md` |
| `main.c` | gcc-compatible driver |

## Memory

The AST is never freed, so its size counts, most of all for C++ with its templates.
`Node`, `Type` and the C++ front end's `Decl` have only the fields that many of them
use. The others are in a `NodeX`, `TypeX` or `DeclX`, allocated when one of them is
first set: read them with `nx(n)->cond`, set them with `nxw(n)->cond`. The reader
returns a pointer to const, so that a write through it does not compile. Each side
record has one owner. Copy with `copy_node`, `copy_type` and `copy_decl`; after a
plain assignment the copy gets its own record at its first write, but would see
later changes of the original's until then.

## Code generation model

Both direct backends (`codegen_x86_64.c`, `codegen_arm64.c`) are deliberately
simple "stack machine" code generators in the style of chibicc: an
expression's value ends up in the primary register (`rax`/`xmm0` on x86_64,
`x0`/`d0` on aarch64); temporaries are pushed on the machine stack. They emit
bytes directly into `.text` of an `ObjFile`, keeping a per-function label table
and fixing up local branches themselves; references to symbols become
relocations. They are the whole backend at `-O0`, and they compile every
function the optimizing backend does not take (see below).

Position-independent code rules (both targets, all output is PIC; the IR
emitters follow the same rules):

* A call to a function: `call foo@PLT` (`R_X86_64_PLT32`) / `bl foo`
  (`R_AARCH64_CALL26`). The linker routes it through the PLT when the symbol
  is preemptible or undefined.
* Address of a symbol that is `static` or hidden, or a string literal:
  `lea foo(%rip)` (`R_X86_64_PC32`) / `adrp`+`add`
  (`R_AARCH64_ADR_PREL_PG_HI21` + `R_AARCH64_ADD_ABS_LO12_NC`).
  The same for a variable that this unit defines, unless `-fPIC` or `-shared`
  is given (`exe_variable`): in a program no other definition can take its
  place. The linker exports those that a shared library refers to.
* Address of any other (preemptible) symbol: load from the GOT,
  `mov foo@GOTPCREL(%rip)` (`R_X86_64_REX_GOTPCRELX`) / `adrp`+`ldr`
  (`R_AARCH64_ADR_GOT_PAGE` + `R_AARCH64_LD64_GOT_LO12_NC`).
* Pointers inside initialized data: `R_X86_64_64` / `R_AARCH64_ABS64`; the
  linker turns them into `RELATIVE` or `GLOB_DAT`-style dynamic relocations.
* Thread-local variables: general-dynamic model. x86_64: `TLSGD` +
  `__tls_get_addr`. aarch64: TLS descriptors (`TLSDESC_*`). In the IR this is
  `IR_TLSADDR` (see Atomic operations and thread-local variables below).

The direct backends keep the frame pointer (`rbp` / `x29`) in every function,
so the code is debuggable and `__builtin_frame_address` works. The aarch64 IR
emitter keeps it for every function that makes a call; a leaf may omit it.
The x86_64 IR emitter has no frame pointer at all: `rbp` is an allocatable
callee-saved register, and every frame address is `rsp`-relative (see
Emitters below). 16-byte stack alignment at calls on all of them. Unreferenced `static`/`inline` functions are not emitted (headers
define hundreds of them and some call functions that do not exist on older
Android versions).

## Optimizing IR backend

Used at `-O1` and above (`opt_level > 0`). Entry point:
`ir_compile_module` (`src/ir.c`), called by each direct backend before it
compiles the rest of the program. `ir.h` is the contract between the passes;
each `.c` file has a header comment describing its own invariants, which are
the reference for the details below.

### The IR

* Not SSA. A virtual register (vreg) may be assigned in several places; a
  promoted C local is one vreg. There are no phi nodes.
* A function is a list of basic blocks (`blocks[0]` is the entry). Each block
  ends in exactly one terminator (`JMP`, `BR`, `CBR`, `RET`, `UNREACHABLE`,
  `TRAP`, `RESUME`) and has no other control flow, with one exception: a call
  that can throw inside an `ND_TRY` ends its block, which then has a landing pad
  (`IrBlock.pad`) as second successor.
* Types: `I32`, `I64`, `F32`, `F64`, and `V128` (a 128-bit vector, produced
  only by the vectorizers). 8- and 16-bit C values are held extended to `I32`.
  Pointers are `I64`. An `I32` in a 64-bit register has undefined upper bits;
  extensions are explicit (`SEXT`/`ZEXT`).
* Operands are vregs or immediates. An address is one base (a vreg, a frame
  slot, or a global symbol) plus an optional scaled index and a constant offset.
  The optimizer forms indexed addresses; the emitters accept every form.
* Calls take scalar arguments as operands. A struct or union passed or returned
  by value is an address of a memory copy; the emitter does the ABI
  classification.
* `ir_verify` checks the structure (terminators, operand types, targets,
  vector ops, use-before-definition) after every module stage. A failure
  prints the function and aborts: it is a compiler bug.

**Exceptions** (docs/CXX.md; the rules are in `src/ir.h`, and `ir_verify` checks
them). A landing pad reads the exception pointer and the selector with `LPAD` and
is entered only by unwinding; `RESUME` goes on with the search. The results of a
throwing call are not live in its pad, and the block after the call has no other
predecessor, so that a pass can put there what belongs behind the call. When a
callee is inlined under a pad, its own pads also take what the caller's pad
catches (`split_pad`), and its `RESUME`s become jumps to the caller's pad. A value
that is live in a pad was live over a call, so it is in a callee-saved register,
which the unwinder restores, or in the frame. Pads are cold in the layout.

### Module driver (`src/ir.c`, `ir_compile_module`)

1. **Build.** Every function that is a definition, live and not an alias is
   passed to `ir_build`. A NULL result leaves it to the direct backend (the
   reason goes to `-fdump-ir`).
2. **Inline, bottom-up.** For each built function, `inlined_of` makes a clone
   of its built IR, runs `ir_tail_recursion`, `ir_inline` (which asks
   `inlined_of` for each callee first) and `ir_optimize_early`. Results are
   memoized by name. A call cycle is cut by a guard: a function whose inlining
   is in progress is offered as built. Once a function is done, nothing needs
   it as built, and that version is freed.
3. **Inline called-once functions, then optimize.** `mark_called_once` flags
   each static function that, after step 2, has exactly one call site among
   the functions that will be emitted (found transitively from the non-static
   roots) and no other reference. `ir_inline_once` then inlines such a callee
   into that one site; there is no growth budget, since the callee's own copy
   is dropped (size limit below). This runs last per function, so a called-once
   body is not pulled into a small wrapper that would then be too big to be
   inlined itself. Each function's clone is then optimized by `ir_optimize`
   and verified.
4. **Reference scan and emission.** Static functions are dropped unless
   something still references them. References come from the calls and symbol
   addresses in the optimized IR, from the recorded references of functions
   the direct backend compiles, from data initializers and from aliases.
   Inline functions and other linkonce definitions of C++, and their data, are
   dropped in the same way: each unit that needs one has its own copy.
   Other non-static functions, functions marked `used`, and constructors and
   destructors are always kept. Each kept function is emitted by the IR
   emitter. When an emitter declines (`ir_emit_*` returns false), the direct
   backend compiles that function from its AST, so its AST references count
   from then on: the scan is repeated and newly kept functions are emitted.
   Only the functions still unreferenced at the end are dropped. Functions
   taken care of (emitted or dropped) are recorded by `ir_handled`, and the
   direct backend skips them.

A large C++ file has millions of instructions waiting for the next step, and an
`IrInst` is mostly zeros. `ir_pack` puts a function's instructions and vregs away
in about a sixth of the room, and `ir_unpack` brings them back. A function is
packed when it is too big to be inlined (`ir_never_inlined`), when more than
`IDLE_INSTS` instructions of smaller ones have been offered since (`add_idle`), and
between optimization and emission. Neither this nor the freeing changes the output.
If the emitter declines a function, one that was dropped may be needed after all;
it is then built again from its AST.

Driver-level switches: `ANDOC_OPT_LEVEL` (see Debugging), `-fdump-ir`.

### AST to IR (`src/ir_build.c`)

* One function at a time. A pre-scan rejects what the IR does not model, and
  the build can still bail on an internal limit. A bail is a `longjmp` back to
  `ir_build`, which returns NULL with a reason, so the function falls back.
* The builder follows the direct backend's semantics (integer widths, operand
  evaluation order, a struct value being its address).
* **Falls back to the direct backend** for: `long double`, `__int128`,
  plain reads and writes of `_Atomic` objects (`x`, `x = v`; the direct backends
  make ordinary accesses of them), atomic operations on types without a scalar
  integer of the same size, variable-length arrays, `alloca`, `asm` statements
  with operands on the x87 stack, in MMX registers or in register pairs,
  computed `goto` and label addresses, `va_start`/`va_arg`/`va_copy` and
  variadic definitions, `setjmp`-like calls, over-aligned locals (alignment above 16), packed bit-fields that
  overhang their storage unit, and builtins the IR does not lower (the list is
  `builtin_in_ir`). Structs and unions by value are built unless
  `ANDOC_IR_AGGR=0`; flexible array members, zero-sized and over-aligned
  aggregates are not.
* **Promotion.** A local that is a scalar, not `volatile`, and whose address is
  never taken becomes a vreg. Everything else gets a frame slot (`IrSlot`).
  Aggregate parameters are stored from their `IR_PARAM` into a slot.
* A structure with a member that the IR does not model (`long double`,
  `__int128`) is fine as long as the member itself is not used
  (`members_in_ir`). For C only with `ANDOC_IR_MEMBERS=1`: `Token` has such a
  member, so that most of andoc's own parser is built by the direct backend.
  In the IR `src/parse.c` is 30% smaller, but takes 2.6 times as long.
* Each scalar load and store gets an alias class (`IrInst.alias`, from
  `alias_class`): one per size of integer above one byte, `float`, `double` and
  pointers. Zero, which means any object, is for character types, for accesses
  through a union member, and for everything with `-fno-strict-aliasing` or
  once the file has an `__attribute__((may_alias))`.
* Blocks are numbered in the order they are placed.
* **Branch hints.** `__builtin_expect(e, c)` with a constant `c` marks `e`
  (`Node.expect`). `gen_cond_br_h` carries the hint through `&&`, `||` and `!`
  to the `IR_CBR` it emits: `IrInst.hint` is +1 when `target[0]` is likely and
  -1 when `target[1]` is (`-fdump-ir` prints `!likely`/`!unlikely`).
* Overflow builtins (`__builtin_*_overflow`, C23 `ckd_*`) lower to
  `IR_ADDO`/`IR_SUBO`/`IR_MULO`.

#### Atomic operations and thread-local variables

`IR_ALOAD`, `IR_ASTORE`, `IR_XCHG`, `IR_RMW`, `IR_CAS` and `IR_FENCE` work on 1, 2,
4 or 8 bytes. The parser drops the memory orders, so all are sequentially
consistent, as in the direct backends. The optimizer has one rule for them
(`ir_is_atomic`): each is a call that may read and write all memory whose address
is known elsewhere. It is not removed, repeated, moved or vectorized, and nothing
known of memory survives it. An unused old value is dropped (dst), which gives
the shorter forms. So that alias analysis sees that a slot escapes, their address
is never a slot, but the vreg of an `IR_ADDR`.

* `IR_CAS` yields the value found; the builder compares it with the expected one
  right after, and stores it there only if they differ. An expected value whose
  address is taken by nothing else (`&e`) stays in a register (`cas_local`).
* x86_64: `xchg` for stores; `lock add/and/or/xor/inc/dec` if the old value is not
  used, `lock xadd`, or a `cmpxchg` loop; `mfence`. `emit_atomic_test` merges what
  follows into the flags: whether a compare-exchange stored, whether the new value
  is 0 (a reference count), and the compare of a load with a constant (a guard).
* arm64: `ldar`, `stlr`, `dmb ish`, and `ldaxr`/`stlxr` loops, with all operands in
  registers before the loop: an access between the two could clear the monitor.

`IR_TLSADDR` is the address of a thread-local variable: pure, and the same
everywhere in a function, so it is numbered and taken out of loops, but only from
blocks that each iteration runs. On x86_64 it is a call for the register allocator
(`ir_is_call`); a TLS descriptor of arm64 writes only x0, x1 and x30, which no vreg
is in. On Windows and old Android, the parser has already made calls of these
variables (`__emutls_get_address`).

### Inlining and tail recursion (`src/ir_inline.c`)

Both run on the clone made by the driver.

* **Tail recursion** (`ir_tail_recursion`, levels 1 and up). A self call in tail
  position becomes a jump to a loop header that takes the parameters as
  vregs. Accepted shapes: the call's value is returned directly, or through
  MOVs, or through one accumulator operation (integer `ADD`, `MUL`, `AND`,
  `OR`, `XOR`), in which case an accumulator vreg starts at the identity
  element. Not done when the function takes or returns an aggregate, or when
  any frame slot has its address taken. It runs again after inlining and the early
  rounds, which may have removed what was in the way (`inlined_of`).
* **Inlining** (`ir_inline`, levels 1 and up). A call to a function with IR is
  replaced by a copy of the callee's IR, placed after the call's block.
  * Size limit (instructions): 30 at `-O1`, 60 at `-O2` and above, 80 for
    functions declared `inline`; `always_inline` ignores the size limit. In C++,
    where nearly every function is inline, the limit below `-O3` is 35, in a loop
    50, and 8 more for each constant argument. In a cold block it is 20. A
    recursive call is unrolled once if the function has at most 100 instructions
    with everything that is inlined into it.
    Callees of at most 12 instructions are taken even past the growth budget.
    Called-once callees (`ir_inline_once`): 2000 instructions when the call
    site is inside a loop, 200 otherwise.
  * Callees whose frame slots total more than 1 KiB (`INLINE_FRAME_MAX`) are
    not inlined unless `always_inline`, so that a recursive caller does not
    carry a large frame at every level.
  * Growth budget: a caller may grow by 4x its size plus 200 instructions.
  * Nesting depth at most 3. A self call inside an inlined copy is not
    inlined. Self-recursion is unrolled once only at `-O2` and above.
  * An aggregate argument is copied to a new slot of the caller, an aggregate
    result is written there; `ir_sroa` then splits them.
  * Not inlined: callees whose entry block is a jump target, `noinline` functions, and calls
    whose argument types do not match the parameters (variadic calls included).

### Scalar optimizer (`src/ir_opt.c`)

Entry points: `ir_optimize` (the full pipeline, below) and
`ir_optimize_early` (scalar rounds only, with no induction variables; used on
callees before they are offered for inlining). Both do nothing below level 1.

#### The rounds

`opt_rounds` repeats one round until nothing changes (at most 6 rounds, plus
one per round that made IV steps, see below):

1. Remove unreachable blocks and compute predecessors.
2. Forward definitions: `t = op ...; v = mov t` becomes `v = op ...` when `t`
   has no other use; a 32-bit load followed by a 32-bit extension of its value
   becomes one extending load.
3. Compute availability of *facts* and walk every block: copy and constant
   propagation, folding, algebraic simplification, redundant-extension
   removal, constant-branch folding, compare-and-branch fusion, and indexed
   address formation.
3b. At level 2 and up: jump threading over known constants (`jump_thread`,
   below), just before the CFG is simplified.
4. Simplify the CFG: jump threading through jump-only blocks (bounded hops),
   and merging a block into its only predecessor.
5. Dead code elimination by global liveness.
5b. At level 2 and up: dominator-scoped value numbering and redundant-branch
   folding (`gvn_run`, below), before LICM.
6. Loop-invariant code motion, repeated until nothing moves (level 1 and up).
7. At level 2 and up: redundant-load elimination (see below), removal of stores
   that the same block overwrites before a read (`dead_stores`), splitting of
   slots (`ir_sroa.c`: a slot of up to 128 bytes whose address does not get away
   becomes one vreg per piece that is accessed) and one induction variable step.

`ir_optimize` lowers constant divisions before the first rounds, and again after
them if propagation has exposed new constant divisors. At level 2 and up the
outer-loop vectorizer runs before the rounds (on the source-form IR, see below),
and the inner-loop vectorizer runs after loop rotation. When a loop was
rotated, LICM and the rounds run again before that: the first block of its body
is now its header, and more loads are sure to be executed. Last, `symbol_bases`
takes the address of a symbol that a loop indexes out of the loop.

#### Facts and propagation

A fact is one definition whose result is a known function of a source at a
later point: `d = const k`, `d = mov s`, `d = add s, k` (i64), `d = addr
[slot | sym | s + off]`, `d = add s1, s2` (i64), `d = shl s, k` (scale 1 to 8).
A fact is available at a point when, on every path from the entry, the last
definition of `d` is that site and its source has not been redefined since.
This is a forward all-paths intersection, so it holds for loops and for
reassigned promoted locals without SSA. A use may be replaced only where the
fact is available.

Invariants: memory is not reordered; a rewrite never changes the value of the
instruction's own result; volatile accesses are never removed or merged.

Limitations: value numbering (below) covers a vreg with several definitions
only within a block, between two of them; loads are not numbered (`mem_opt`
handles them).

#### Value numbering and redundant branches (`gvn_run`, level 2 and up)

Runs once per round after DCE. It computes dominators (`compute_dominators`)
and the definition count and site of every vreg, then:

1. Walks the blocks in reverse postorder (dominators first). A pure
   instruction (integer and FP arithmetic, shifts, compares, conversions,
   bit operations, `IR_ADDR` on a vreg base; not division, loads, calls,
   `IR_CONST`, `IR_MOV`, or a frame-slot/symbol `IR_ADDR`, which the emitters
   rematerialize more cheaply than they could keep a value live) is keyed by
   (op, type, from_type, bits, signedness, cond, operands, address fields).
   An operand is a *canonical* vreg: single-definition, its definition
   dominating the use, looked through single-definition copies, or an
   immediate. Commutative integer ops and integer compares (mirroring the
   condition) order their operands. If an earlier entry with an equal key
   dominates this instruction, the instruction becomes `dst = mov other`; an
   instruction whose result vreg has exactly one definition is added to the
   table.
2. For every block ending in `cbr`/`br`, looks at the strict dominators that
   end in a conditional branch on the same condition (a `cbr`, or a `br` on a
   single-definition compare result, are compared in the same compare form;
   other `br c` compare as the truth of `c`). If one successor `S` of that
   dominator has the dominator as its only predecessor and dominates the block,
   the dominator's outcome on that edge is known: the same condition is true or
   false, and an integer compare with the inverse condition the opposite. The
   branch becomes a `jmp`; the unreachable arm is removed by the next round.

Soundness: let I1 dominate I2 and let every operand be single-definition with a
definition dominating I1. After the last execution of an operand's definition
before I2, I1 must execute again before I2 (any path from the entry to I2
contains I1), so I1 and I2 see the same operand values and I1's result is the
value I2 would compute. A result vreg with one definition holds that value
until I1 runs again. For branches, an edge `D -> S` with `S` having `D` as
its only predecessor is the last edge taken out of `D` on every path that
reaches a block dominated by `S`. No webs are assumed: a multiply-defined vreg
is never used as an operand or as a table entry (only as the destination
being replaced, which is always correct). `ANDOC_IR_GVN=0` disables the pass.

**Dereferenced pointers are non-null** (step 3 of `gvn_run`). A non-volatile
scalar `load`/`store` whose address is a vreg base (no index, offset below 4096
in magnitude) proves, like gcc's `-fdelete-null-pointer-checks`, that the
base's canonical single-definition vreg (copies looked through, as in value
numbering) is non-null at every point the access dominates: reaching the
access with a null base is undefined behaviour. At such points `cbr`/`cmp` of
an i64 against 0 with `eq`, `ne`, `ugt`, `ule`, `ult`, `uge` is decided (the
`cbr` becomes a `jmp`, the `cmp` a constant). Dominance makes a dereference in a
sibling branch or only on one path into a join prove nothing; multi-definition
pointers are never used (a reassigned pointer is a different value). A base
defined by a constant is skipped, and the offset cap keeps an integer-derived
address like `x + 0x1000` (index-free base `x` that is really a number) from
passing as a pointer, as it does for index forms, which are skipped entirely.
`-fno-delete-null-pointer-checks` disables it (`-fdelete-null-pointer-checks`
re-enables, the default).

Multi-definition pointers (a loop that picks its item from one of two arrays
and copies it into one vreg) are handled by `nonnull_flow`, a forward
must-analysis over blocks: a dereference of v sets v's bit, `d = mov s` copies
s's bit, any other definition of d clears it, a block's entry set is the
intersection of its predecessors' exit sets (entry: empty), iterated to a fixed
point (nothing is folded if it does not converge). A vreg with a constant
definition, or a copy of one, never gets a bit from a dereference, so a
literal-address base cannot prove anything.

#### Keeping the rounds cheap

A generated file (Cython's, for example) has functions of thousands of blocks
and tens of thousands of vregs, so no pass may keep a bit per block and vreg or
visit every block for every loop:

- Most vregs live in one block. The dataflow passes (`dce`, `nonnull_flow`, the
  register allocator's `block_live_in`) number only the vregs that some block
  reads before it writes them, and keep bits for those.
- A dataflow pass revisits a block only when a neighbour's set has changed.
- `compute_dominators` builds the dominator tree and numbers it, so
  `dominates` compares two intervals.
- `mem_collect` keeps only the facts that another load of the same address
  could use, and finds them by hash.
- Separate loops have their IV steps in the same round; only loops inside or
  around one that had a step (`iv_done`) wait for the next.
- `IrInst` is kept small, and `ir_compile_module` frees each function's IR as
  soon as it is emitted.

#### Jump threading over known constants (`jump_thread`)

Target: the slot lookup `f = p->nb ? p->nb->add : NULL; if (f) ...`. The NULL
arm assigns the constant 0 and joins a block J that only branches on `f`, so
the hot path pays a `jmp` and the join. A block J qualifies when it ends in
`br v` or an integer `cbr`, has at most 4 other instructions, and all of them
are side-effect-free definitions (no stores, calls, volatile loads) and J has at
least two predecessors. For each predecessor P that ends in `jmp J`, the
pass scans P forward, tracking vregs whose value is a constant (`const`, `mov`
of a constant or immediate; every other definition forgets the vreg), then
applies J's instructions to that state the same way and evaluates J's branch. If
it is decided, P gets copies of J's instructions and jumps to the chosen
successor S instead. Soundness on this non-SSA IR: the scan gives the value at
the end of P (the last definition wins), J's own redefinitions are honoured
because J's instructions are stepped before the branch is evaluated, and the
copies run in exactly the state on entry to J from P, so everything J defines
is still defined on that path (dead copies are removed by DCE). Not done when
J == P or S == J. If J dominates one of its own predecessors (a loop header),
it is threaded only when every predecessor is, so J disappears and the loop
does not gain a second entry (irreducible flow). The next `simplify_cfg` merges
J into its only remaining predecessor, so the hot path falls through. The branches that were
taken on the way count too: P's single predecessors are followed upwards (at most
6), and a condition that such a branch has decided (`JtFact`: `v cond x`, until v
or x is defined again) decides an equal, opposite or weaker one in J. That is for
code that tests one flag several times in a row, such as whether a string is long.
There P may also end in a branch with J on one side; the copies then get a block
of their own. Branch
hints stay on J's `cbr`, which is not copied; P keeps its own terminator
shape. `ANDOC_IR_JT=0` turns the pass off.

#### Redundant loads and store-to-load forwarding (`mem_opt`)

A second availability problem over memory facts: each non-volatile scalar load
or store makes the fact "memory at this address holds the value of vreg `v`".
A later load with the same address and compatible size becomes a copy (or an
extension or truncation of the stored value).

Two accesses with different alias classes (see AST to IR) are to different
objects. Otherwise the base decides:

* A frame slot whose address is never taken is reached only through its own
  slot addresses (and an aggregate `IR_PARAM` that fills it).
* Distinct symbols and distinct slots are distinct objects.
* An access through a vreg pointer may reach any symbol, any address-taken slot
  and any other vreg pointer, but not a different byte range off the same base.
* Calls, copies and zeroing may write everything except non-escaped slots.

A fact dies when a vreg it names is redefined or when memory it may describe is
written. Vector loads are not replaced. Disabled by `ANDOC_IR_MEMFWD=0`, and
skipped for very large functions (fact and block limits in the code).

#### Loop-invariant code motion (`licm_step`)

Finds one natural loop (a back edge `p -> h` with `h` dominating `p`) with an
invariant instruction, moves it to a preheader, and repeats outward. An
instruction moves only if it is pure and cannot trap (integer arithmetic except
division and remainder, conversions except float-to-integer, floating-point
arithmetic, compares, constants, address computations), its dst has no other
definition, every use of its dst is dominated by it, and every vreg it reads is
either not defined in the loop or was itself hoisted. Stores, calls and
division never move. A load moves (level 2 and up) when nothing in the loop may
write its memory (`may_write`: alias class, base and offset) and its block is
executed in each iteration, before anything that could leave the loop
(`load_can_move`): so it runs only where it did before.

At level 2 and up, `licm_step` also takes the wide immediates of the loop: an
I64 integer operand outside the signed 32-bit range (an instruction the
emitters would build with a `movabs` each iteration). Each distinct value gets
one vreg, defined by `IR_CONST` in the preheader, and the instructions read that
vreg. `rewrite_val` does not turn such a constant back into an immediate at
level 2, so the two passes do not undo each other.

#### Induction variables (`iv_step`, level 2 and up)

One step per loop nest and round, in at most 64 rounds, and at most 4 new IVs
per loop.

* **Pointer IVs** (`iv_try`): an affine `i64` chain of a basic IV (`base +
  sext(i) * size` and similar) becomes a pointer that is advanced by the same
  step in the loop and initialized in the preheader. When the chain's
  coefficient of the IV is a constant (`iv_coef`), the step is an immediate;
  otherwise (a multiplication by a run-time value) it is computed once in the
  preheader as the chain evaluated at `i + step` minus the chain at `i`.
  `i + constant` is no candidate: it costs one instruction, or none in an
  address.
* **Shared counter** (`iv_widen`): a signed `I32` counter used through `SEXT`
  as an index gets one `I64` counter shared by all those uses, and signed
  compares against an invariant bound are rewritten to use it (linear function
  test replacement). Only for signed tests: an unsigned counter must not be
  widened. This relies on signed overflow being undefined in C.

#### Stored values for the next iteration (`src/ir_carry.c`, level 2 and up)

`a[i] = a[i - 1] + b[i]` waits in each iteration for a load of what the last one
stored. In a loop of one block, after vectorization, such a load becomes a copy
of a register that is set at the store, and the first value is loaded before the
loop. Addresses are compared as sums of values from the start of the iteration.
Nothing in between may write there: only stores to another part of the same sum
or of another alias class are allowed.

#### Partly redundant loads (`load_pre`, level 2 and up)

At a load in a block with several predecessors, some of them may have the value in
a register, by a load or a store that is still good. Those copy it into a new vreg
at their end. The others load it at theirs, if they go nowhere else, or on their
edge into the loop, if the block is in a deeper one than they are; two loads at
most are added, and no path loads more than before. This keeps `depth++; f();
depth--;` in a loop from loading what it has just stored, and values in registers
where only a `catch` loses them. It runs once, after the vectorizer, which wants to
see the loads where they are.

#### Narrow stores (`narrow_stores`, all levels)

A store of 1, 2 or 4 bytes takes the value from before a `SEXT`, `ZEXT` or `AND`
that changes only the bits above those it writes.

#### Masked indexes (`mask_exts`, all levels)

`x & c` of 32 bits, `c` not negative, extended to 64 is a zero extension; with a `c`
of 255 or 65535 it is one of the low bits of `x` itself, without the `AND`.

#### Division by constants (`lower_const_divs`)

`x / d` and `x % d` for a constant `d` become a high multiply (`IR_SMULH`/
`IR_UMULH`) with shifts, using the Granlund-Montgomery magic numbers. Signed
for `|d| >= 2`; unsigned for non-powers of two `>= 3`. Powers of two are shifts
already. A division that is known to be exact (`IrInst.exact`, from the
difference of two pointers) is a shift and a multiplication by the inverse of the
odd factor. The lowering is always on (`lower_const_div`). Checked on the host
against C division for the divisors in `tests/ir/opt_check.sh`.

#### Loop rotation (`loop_rotate`, all levels)

A loop header with at most nine instructions (`ROTATE_MAX`; the others pure or
loads, the last a conditional terminator) is copied into each of its back edges, so each iteration
runs one conditional branch and no jump. The original header stays for the first test. A header that chooses between two
blocks of the loop is not copied: the loop would get two entries.
(`ir_compute_cfg` and `split_loops` do not take a cycle with two entries, from
`goto`, for a loop.) Vregs that the header defines only for itself get new names
in the copies.

#### Levels

| Level | Passes |
| --- | --- |
| `-O1` | build, inlining (size 30), tail recursion, scalar rounds, LICM, division lowering, loop rotation |
| `-O2` / `-Os` / `-O3` | all of `-O1`, plus self-inlining, redundant loads, IV steps, outer-loop and inner-loop vectorizers |

`-Os` and `-Oz` map to level 2; `-O3` behaves as `-O2` in the IR. `-Ofast`
also sets fast-math (see the vectorizer). Level 3 is not distinguished from
level 2 anywhere in the IR passes.

### Loop vectorizers (`src/ir_vec.c`)

Both run at level 2 and up and can be turned off with `ANDOC_IR_VEC=0`.

* **Inner loops** (`ir_vectorize`). A rotated innermost loop that is one block
  becomes a 128-bit loop with a scalar remainder. Blocks before the loop test the
  trip count, then runtime overlap tests where two accesses may alias (only
  when a base is a pointer value), then a vector loop (`IR_VLOAD`, `IR_VBIN`,
  `IR_VSTORE`) and a reduction epilogue (`IR_VEXTRACT`). The scalar loop stays as
  is and runs the remainder, so no phis are needed.
  * Accepted: 4-byte elements (I32/F32, four lanes) or 8-byte elements (I64/F64,
    two lanes); contiguous accesses; integer add/sub/and/or/xor/mul (I32 only)
    and shifts by constants; fp add/sub/mul/div; moves; bit casts; I32 to F32
    conversion (I64 to F64 on arm64 only); induction variables used as data
    (`iota`); reductions `s = s op x` (widened I32 to I64 sums included).
    Floating-point reductions only with `-ffast-math` (`opt_fast_math`).
  * Refused: calls, division, mixed or narrow element sizes, non-contiguous
    accesses, temps live after the loop, and trip conditions other than
    `<`, `<=` and `!=` with a unit-step counter, or `<` and `!=` of a pointer that
    walks over the elements (`for (; p != e; p++)`, so also a range-for over a
    `std::vector`). `late_steps` first moves the step of `*p++` to the loop's end.
  * Cost model: at most 10 live V128 values; on x86_64, an `I64` arithmetic
    shift and an `I64` to `F64` conversion are refused because SSE2 emulates
    them badly.
* **Outer loops** (`ir_vectorize_outer`). Runs on the first optimization's
  output, before IV strength reduction and rotation, so addresses are still
  `base + sext(i*n + j) * size`. It vectorizes an outer loop over lanes when the
  body (including one inner loop) is uniform across lanes, for example matmul's
  `j` loop. Each lane runs the source operations in source order, so no
  fast-math is needed. Runtime hulls of the accesses decide between the vector
  and the scalar version, except for accesses to different frame slots; without any,
  a constant number of iterations that the lanes divide leaves no scalar version.
  `move_bases_out` first rewrites the address of `a[k][j]`, whose row is computed in
  the loops, to one with the array as its base (undone if the nest is refused).

This code is only produced after inlining. The vectors that a program declares itself
are `V128` (or `F64`, for 8 bytes) from the start and are worked on by `IR_INSN`
(docs/SIMD.md); loops that have them are not vectorized again.

### Register allocation (`src/ir_regalloc.c`)

Called by each emitter. Steps:

1. **Webs** (`build_webs`). A vreg with several definitions is split into
   webs: definitions that reach a common use are merged with union-find. Each
   web gets a vreg of its own; the web holding the first definition keeps the
   original number. Unrelated reuses of one name then do not interfere.
2. **Loop splitting** (`split_loops`). For each outermost loop that contains a
   call, a value referenced both inside and outside the loop is renamed inside
   it, with copies at the loop's entry and exit (at most 256 per loop). Vregs
   tied to aggregate call results and V128 values are left alone.
3. **Copy sinking** (`sink_copies`). A copy `d = mov s` before a two-way
   branch whose result is live into only one successor moves to the start of
   that successor when the successor has no other predecessor (the copy of a
   call result into a variable that only the error path reads, say). The
   other path no longer runs it, and s and d stop overlapping.
   (**Uses of copies**, `use_copies`, comes after step 4, at level 2 and up.) After
   `d = mov s`, all later uses of s read d, if d has the value at each of them: then
   s ends at the copy and the two can have one register. When there are calls after
   the loop with the copy, the uses there read a new vreg, set at the loop's exit, so
   that d does not have to outlive them.
4. **Rotation sinking** (`sink_rotations`). In `T = mov V; ...; V = mov N`
   (Cython's `tmp = t; t = r; Py_DECREF(tmp)`), V's old and new values are
   live together while T is used, so the three need three registers and two
   copies. The copy `V = mov N` moves past the uses of T: through a region of
   blocks entered only from its block or the region, that do not read V or
   write V or N, and into which T is live. It goes to the first join (the only
   exit where V is live, all of whose predecessors are in the region), or
   else onto every exit edge where V is live: before the terminator of a block
   whose successors all leave the region, at the start of a successor with no
   other predecessor, or in a new block that splits the edge, placed right
   after its source. Self-loops and back edges into the copy's block are exit
   edges like the others. All rotations of a function are done in one pass,
   with the live-in sets of V and N recomputed after each. The soundness
   argument (multiple definitions per vreg included) is in the comment above
   `sink_rotations`. Copy coalescing then gives T and V one register.
5. **Liveness and ranges.** Bitset liveness (`block_live_in`), then per vreg a sorted list of
   inclusive position ranges. Instruction `k` reads at `2k` and writes at
   `2k+1`, so an operand whose range ends at `2k` may share a register with the
   result of the same instruction. Holes between ranges are free for other
   vregs.
6. **Calls.** A vreg that is live across a call may only take a callee-saved
   register or a spill slot. A V128 that crosses a call is spilled up front,
   because no vector register survives a call in either ABI.
7. **Copy coalescing.** `d = mov s` whose ranges are disjoint are merged into
   one interval before the scan, so the copy becomes a same-register move
   that the emitters elide. Copies are taken hottest first. `split_loops`'
   copies (`IrInst.split_copy`), vregs tied to aggregate calls, truncation
   aliasing, V128 and rematerializable vregs are left alone. A merge is
   skipped when the two values' hottest references differ tenfold in block
   weight and the merged weight would fall below half the heavier one's (a
   hot value would be dragged into a cold one's long range). After the scan
   a merged interval that was spilled is taken apart: each member, with its
   own ranges, takes a free register if one is left (heaviest first) and is
   spilled on its own otherwise.
8. **Linear scan** over vregs by first position, with separate integer and fp
   pools. Preferences (hints): `dst = mov src` and two-operand-like ops prefer
   the source's register. Among the free registers, caller-saved ones are
   chosen first for vregs that do not cross a call. If none is free, the vreg
   takes the register whose conflicts are lightest, spilling those conflicts
   when they are all lighter than it; otherwise the vreg itself is spilled.
   **Truncation sharing.** `d = trunc.i32 s` takes s's register, and d is not
   entered in the occupancy lists, when s and d have one definition each, every
   range of d lies inside a range of s, and s's definition is not inside a
   range of d. s then holds the same value wherever d is live and already
   occupies the register there. The IR leaves the upper half of an I32
   undefined and the emitters' truncation is a (same-register elided) move,
   so no consumer can tell. If s is later evicted, each vreg sharing its
   register is placed again (a free register, else a spill slot).
9. **Rematerialization** (`compute_remat`). A vreg with one definition, an
   `IR_CONST` or an `IR_ADDR` of a symbol or frame slot (no index, no vreg
   base), whose every use the target accepts (`IrTarget.remat_def` and
   `remat_use`) is *rematerializable*. When it ends up without a register its
   location is `IRL_REMAT`: it gets no spill slot, its definition emits
   nothing, and the emitter recomputes the value at each use (a `mov` of an
   immediate, a `lea`, or the load of a GOT entry). It costs the same as a
   reload and saves the store and the slot. Such a vreg weighs less than any
   other vreg (it is the first to lose a register), and `split_loops` does not
   copy it around a loop. The values the loop-invariant code motion hoists
   (symbol addresses, constants) are typical.
10. **Spill weights.** `num / len`, where `num` sums `10^min(loop_depth, 4)` over
   the vreg's references and `len` is the number of positions it is live.
   Spill slots (never given to a rematerialized vreg) are first-fit and shared by vregs with disjoint ranges; V128 gets
   a 16-byte slot.

Three wishes of the target (`IrTarget`): `remat_free` names uses for which
recomputing costs nothing (a constant that is stored or passed, the slot address
of a load): a value with only such uses gets no register. `wants` names the
register that a parameter arrives in or that a call takes a value in
(`ANDOC_RA_WANTS=0` turns it off). `call_fp` are registers that a value that is
live at a call may not have, because call setup writes them.

Last, `thread_jumps` removes the blocks that only jump, now that copies within
one register are known. A vreg that such a copy read is marked `also_read`: it has
more uses than the instructions show, which matters to emitters that fold a
definition into its only use.

Invariant: the allocator never assigns a register outside the target's lists,
so the emitters can use the rest as scratch.

Before step 3, at level 2 and up:

* **Layout** (`ir_layout`, `src/ir_layout.c`). A block is cold when it cannot
  be reached from the entry over likely-or-unhinted edges. An edge is unlikely
  when it is the hinted-against side of a `CBR`, or when it leads into a
  doomed block (one that can only end in `UNREACHABLE`, a trap or a resumed
  exception; a least fixpoint). Hot blocks keep their order and cold blocks move to the end of
  the function, so the hot path falls through. A cold block weighs 1 in the
  spill weights whatever its loop depth.
* **Unused parameters** (`drop_unused_params`). An `IR_PARAM` whose result is
  never read is removed, so it takes no register and no entry move (which
  could otherwise overwrite the incoming register of a later live parameter).
* **Late prologue** (`src/ir_shrink.c`; not on Windows, whose unwind tables want
  it at the entry). A way through the function that makes no call and uses no
  slot or callee-saved register needs no frame. The blocks that need one, with all
  that can be reached from them, form a set without a way out, so the prologue
  (`IR_ENTER`) goes on the edges into it, and a return outside it is a plain `ret`.
  A small returning block that both sides reach is copied. `ir_split_frame`, here,
  gives the values that are live across calls in the set new vregs with copies on
  those edges: a parameter would else be in a callee-saved register from the entry
  on. `ir_place_frame`, after the allocation, looks at the locations and places the
  prologue, or leaves it at the entry.

Loop depth is computed in `ir_compute_cfg` from natural loops: each DFS back
edge `p -> h` adds one to every block that reaches `p` backwards without
passing `h`.

### Emitters (`src/ir_emit_x86_64.c`, `src/ir_emit_arm64.c`)

Each emitter calls `ir_regalloc`, checks what it can emit, lays out the frame, and emits the function with the same
symbol, binding and section rules as the direct backend. It returns false
only before writing any bytes, which sends the function to the direct backend.

**x86_64** (SysV, SSE2 only: no SSE3 or later).

* Integer pool (every function): `rsi rdi r10 r9 r8` (caller-saved, listed
  first so that a function which fits in them pushes nothing; the ones without a
  REX prefix before the others) and `rbx rbp r12 r13 r14 r15` (callee-saved).
  `xmm2`-`xmm14` for fp; a value that is live at a call gets none of
  `xmm2`-`xmm7`, the argument registers.
* Frame: the callee-saved registers used are pushed right after entry, then
  `frame_sub` bytes are subtracted from `rsp`. A function that calls, or has a
  16-byte slot, keeps `rsp` 16-aligned at its body: the outgoing argument area
  is at `rsp+0`, the slots are above it, and `frame_sub` includes an 8-byte pad
  when an even number of registers is pushed. A leaf keeps its slots in the red
  zone below `rsp` when they fit in 128 bytes.
* Call setup is a parallel move. Each register argument is a unit that writes
  its argument registers and reads one general register (its vreg, or an
  aggregate's base). A unit runs once no pending unit reads a register it
  writes. On a cycle, one register is stashed in a frame slot (`stash_slot`,
  five 8-byte slots: rdi, rsi, r8, r9, and an indirect target), and the reads of
  it use the slot. Entry does the same for the incoming parameters.
* Scratch: `rax rcx rdx r11 xmm0 xmm1 xmm15`, used for addressing, division and
  block copies. `rcx` and `rdx` are argument registers, but never allocated.
* Rematerialized vregs (`IRL_REMAT`, `vrm` returns `RM_REMAT`, which no
  encoder accepts: using one as a memory operand is an internal error, not a
  miscompile). `x86_remat_use` lists the operands that may be remat: compares
  and branches, `add sub and or xor`, `mov`, the value and base of stores and
  loads, `IR_ADDR` bases and scalar call arguments; any other use keeps a
  normal spill. `remat_into` recomputes into a register without touching the
  flags (`mov imm`, never `xor`): `lea` of a slot or local symbol, `mov` from
  the `REX_GOTPCRELX` entry. The readers: `gpr_of` and `mov_int` (the
  generic fallback: compute into the scratch or the destination register),
  `addr_mem` (a slot or local-symbol base folds into the operand), call setup
  (a unit that reads no register, so no cycle), and the folds below. A
  constant operand of an ALU op or compare is an immediate (`remat_imm`);
  `k - x` is `mov t, k; sub t, x`. A compare or ALU op against the address of
  a non-local symbol with offset 0 reads the GOT entry itself, `cmp %reg,
  sym@GOTPCREL(%rip)`, with plain `R_X86_64_GOTPCREL`, not the relaxable `REX_GOTPCRELX`, so that
  a linker never rewrites the ALU form. `IR_ADDR` of a non-local symbol is one GOT load.
* Peepholes: a flag-setting ALU op on the same register is reused for a zero
  test of the next branch; a test or compare with zero of a vreg that the
  previous instruction tested or compared with zero (`flags_cmp`) is skipped,
  since the flags still hold (a block start clears them); a commutative op whose
  second operand is already in the destination register is done in place;
  `dst = a + b` or `a - imm` into a different register is one `lea`; a multiply
  by 3, 5, 7, 9 or 15 is `lea` forms (7 is `lea` then `sub`, 15 two `lea`s);
  indexed addresses use SIB.
* A load whose value only the next instruction reads becomes that one's memory
  operand (`fold_load`): ALU operations, compares, `and` with a branch, SSE
  arithmetic, and the target of an indirect call. Never where it would read more
  bytes than the load did.
* A load, an ALU operation and a store of the result to the same address, with no
  other use of either value, are one instruction on memory (`emit_op_mem`), but not
  with a 16-bit constant, which is slow to decode. A branch on whether the result is 0 takes
  the flags of it. `lift_empty_moves` first gets copies within one register, which
  are no code, out from between such instructions.
* Block copies of more than 32 bytes and zeroing go 16 bytes at a time, unrolled
  up to 64 bytes (128 in a loop).
* `shorten_jumps`: when the function is complete, jumps to near targets are
  rewritten in their two-byte form, and the code, relocations, call sites and
  landing pads move up. Not for a function with an `asm` statement.
* Vectors: `pmuludq` emulates the I32 lane multiply; the packed operations
  use `movups`, since a spilled vector may be unaligned in a leaf.

**arm64** (AAPCS64).

* Allocatable integers: `x9`-`x15` (caller-saved), `x19`-`x28` (callee-saved).
  Allocatable fp: `v16`-`v30` (caller-saved), `v8`-`v15` (callee-saved; only the
  low 64 bits are preserved, which is all a scalar fp vreg uses).
* Frame shapes: `FM_NONE` (leaf, no frame), `FM_LEAF` (leaf with slots or
  callee-saved registers), `FM_BOTTOM` (non-leaf with a small frame) and
  `FM_TOP` (general non-leaf frame, `x29` as the frame base).
* Rematerialized vregs (`IRL_REMAT`): every read of an integer vreg goes
  through `gp_src` / `load_reg`, which compute the value into the scratch (or
  argument) register the caller gave for a spilled value, with code that uses
  no other register, so every use is accepted. Only values that cost one
  instruction per use, like the reload they replace, are rematerialized: a
  constant of one `movz`/`movn`, or a slot address that is one `add rd, base,
  #slot` (small frames). Symbol addresses (`adrp` + `add` / `ldr`) are spilled
  as usual.
  The definition emits nothing; a rematerialized zero reads as `xzr` where
  `is_zero_vreg` is used.
* Peepholes: compares with zero use `cbz`/`cbnz`; remainders are a quotient and
  an `msub`; indexed addresses use the register-offset form with `lsl`; a
  multiply by 2^k+1 is `add d, x, x, lsl #k`, by 2^k-1 `sub d, x, x, lsl #k`
  then `neg`.
* Callee-saved registers, and block copies and zeroing, go in pairs (`stp`, `ldp`).
* Vectors: NEON `q` registers, using the native lane operations.

Each emitter declines a function it cannot emit, and the function then goes to
the direct backend. x86_64 checks everything in `precheck` before writing bytes
(for example a block copy over 1 GiB, or an aggregate the classification
cannot place). arm64 declines a function with a V128 parameter, result, call
argument or call result (`vec_unsupported`), and rolls back if a branch target
is out of range.

## ABI notes

* LP64 on both targets: `int` 4, `long` 8, pointers 8.
* `char` is unsigned on aarch64, signed on x86_64.
* `long double` is 16 bytes. Android (both arches) and aarch64 Linux use IEEE
  binary128; x86_64 Linux uses x87 80-bit. Arithmetic on binary128 is done by
  calls to the compiler-rt/libgcc soft-float routines (`__addtf3`, ...), which
  AndoC provides in its runtime library `libandoc_rt.a`, linked into every
  output. The C23 functions that a C library lacks are in `libandoc_c23.a` and
  `libandoc_c23_gnu.a` (docs/C23.md). `long double` functions are always compiled by the direct backend.
* `va_list`: x86_64 `struct { unsigned gp_offset, fp_offset; void *overflow_arg_area, *reg_save_area; }[1]`;
  aarch64 `struct { void *__stack, *__gr_top, *__vr_top; int __gr_offs, __vr_offs; }`.
* Struct passing/returning follows the psABI classification (x86_64:
  INTEGER/SSE eightbytes, memory for > 16 bytes; aarch64: HFAs in SIMD
  registers, composites <= 16 bytes in general registers, larger ones by
  reference, returns > 16 bytes through `x8`). Both backends implement it.

* Char and short parameters: AAPCS64 and the Windows convention leave the
  register or stack bits above them unspecified, so the callee extends them
  (the IR builder after its `IR_PARAM`s, the direct backend by storing and
  reloading them). On x86_64 Linux and Android the caller extends.
* Unnamed bit-fields: on aarch64 their type counts for the alignment of the
  structure, for a zero-width one even in a packed structure; on x86_64 not.

### Bit-precise integers (`src/bitint.c`, `src/bitint_limbs.h`)

`_BitInt(N)`, N up to 65535, is `TY_BITINT` while a file is parsed. At the end
of `parse()`, and only if the file used such a type, `lower_bitints` rewrites
the function bodies to ordinary integer operations on limbs and calls into the
runtime library, and turns the types themselves into ordinary ones, so neither
backend knows about them. Up to 64 bits the type becomes the char, short, int
or 64-bit type of its size and the operations are done in 32 or 64 bits,
extended only where the high bits matter. Above, it becomes a structure of
64-bit limbs, so 65 to 128 bits go through the IR too, which `__int128` does
not. Short `+ - & | ^ ~`, comparisons and copies are expanded in place;
multiplication, division, shifts, floating conversions and long operands call
`runtime/bitint.c` and `runtime/bitint_fp.c` (`__andoc_bi_*`). Constant
expressions use the same limb routines in the compiler.

* Size and alignment. Up to 64 bits: those of the smallest standard type with
  N bits. Above: x86_64, 64-bit limbs, alignment 8 (psABI); aarch64, 128-bit
  limbs, alignment 16 (AAPCS64).
* Unused high bits are unspecified in both ABIs. AndoC writes them as copies
  of the sign bit or zeros, and never relies on them in a value read from
  memory, a parameter, a call result or `va_arg`. A local variable whose
  address is not taken is known to be extended and is not extended again.
* Passed and returned like a structure of its limbs above 64 bits, and like
  the integer type of its size below, without promotion in variadic calls.
* Windows. Microsoft defines no ABI for the type. AndoC does what Clang does:
  the x86_64 layout, up to 64 bits in a register, above that by reference to a
  copy and returned through a hidden pointer. On the native target bit-fields
  of these types follow Microsoft's rules (below), in a unit of the whole type.
* Bit-fields. Elsewhere a field may begin at any bit from which it fits in the type when
  the type is placed at a multiple of its alignment.
* `_Atomic` works up to 64 bits. Wider atomic types are rejected: they would
  need a lock shared by all code in the process (libatomic), which is not one
  of Android's system libraries.
* A `_BitInt` has no integer promotion; between types of one width the
  standard integer type wins. The checked arithmetic of `<stdckdint.h>` is
  computed exactly in a wider `_BitInt`.

### `asm` statements (`src/asm_stmt.c`, `src/ir_asm.c`)

* **Parser** (`asm_node`). `asm_constraints` reads the constraints and settles
  for each operand what it is: a register of a class, or of a set of registers;
  memory; a constant; a flag. With several alternatives the cheapest one that
  fits all operands is taken, once for the whole statement. Register outputs
  are assigned to local variables, and assignments to the lvalues follow the
  statement, so bit-fields and `_Bool` need nothing special. Memory operands
  are addresses. After an `asm goto` with results, each label first gets a
  block with the assignments. A branch of an `if` with a constant condition
  that cannot run is dropped if it has an `asm` and no label, at every level:
  such statements often have operands that no constraint accepts.
* **Registers.** `asm_pick` gives every operand a register, by backtracking,
  with the clobbers, early clobbers and shared inputs taken into account. The
  text of the template is then made (`asm_text_of`) and goes to the assembler
  (`asm_statement`), which appends to the section. Labels of `asm goto` have
  the names `.Lasm.<id>.<k>` in the text and are patched like other branches.
* **Direct back ends.** Inputs are evaluated into the frame and loaded into
  their registers; results are stored from there. The callee-saved registers in
  clobber lists are saved for the whole function, not just around the
  statement: code that switches stacks names them in an empty statement.
* **IR.** `IR_ASM` has the inputs and addresses as arguments; an `IR_ASMOUT`
  directly after it defines each result, and one per label tells whether it
  was taken (a branch on it that nothing else reads becomes the jump of the
  statement itself). `ir_asm_prep` folds constants and addresses into the
  operands before register allocation. The allocator keeps values that live
  across the statement out of its registers, prefers the registers that the
  operands want, and `ir_asm_assign` then chooses. An empty `asm` with `"+r"`
  or a `"memory"` clobber costs no instruction.
* **What the optimizer may do.** A statement that is not `volatile` and writes
  no memory goes when no result is used. No load or store moves across a
  `"memory"` clobber, and nothing is assumed about memory operands. Statements
  are never merged. A variable that is a memory operand stays in memory and is
  addressed from the frame register, which stack switching relies on.
* Limits: no AVX-512 mask registers (`k`); global register variables only for
  the stack pointer; on aarch64 a statement that clobbers `x29` makes the
  function use the direct back end.

### Complex numbers (`src/complex.c`, `src/ir_complex.c`)

`float`, `double` and `long double _Complex`, and GNU's complex integers, are
`TY_COMPLEX` while a file is parsed. At the end of `parse()`, and only if the
file used such a type, `lower_complex` rewrites every operation into operations
on the two parts, kept in temporaries, and turns the types into structures of
two members (`Type.is_complex` stays set). Constant expressions are computed in
binary128, whatever the host's `long double` is, and rounded to the type.

* In the IR, a complex value of `float` or `double` parts is two vregs. A local
  variable, an argument, a parameter and a result are such pairs too, not
  aggregates in memory, so functions with them are inlined. The imaginary part
  of a result is the `IR_RES2` after the call. After `ir_optimize`,
  `ir_lower_complex_abi` replaces the pairs at calls, parameters and returns by
  the form below. `long double _Complex` is left to the direct backend, like
  `long double`.
* An operand of real type is not converted to a complex one: `x * z` is two
  multiplications, and `x + z` leaves the imaginary part alone. `x - z` negates it.
* Multiplication is done in place: `(ac - bd) + (ad + bc)i`. Only if both parts
  are NaN is `__mulsc3` (`__muldc3`, `__mulxc3`, `__multc3`) called, which finds the
  infinities that Annex G asks for. In the IR this is `IR_CXMUL`: a call of a
  local function of the object file that saves every register a vreg may be in,
  since a real call would force the values of a loop out of the registers
  (SysV has no callee-saved xmm registers).
* Division calls `__divsc3`, `__divdc3`, `__divxc3` or `__divtc3`, which scale
  the operands so that no intermediate result overflows. Division by a real
  number is done in place.
* `-ffast-math`, `-fcx-limited-range` and `#pragma STDC CX_LIMITED_RANGE ON` use
  the textbook formulas for both, without a check or a call;
  `-fcx-fortran-rules` for multiplication only.
* The functions are in `runtime/complex.c`, the x87 ones in
  `runtime/c23/complex_x87.c`.

How they are passed and returned; when the registers have run out, both parts
are in memory:

| | x86_64 SysV | AArch64 | Windows x64 |
| --- | --- | --- | --- |
| `float` | one SSE register, two parts | two SIMD registers | 8 bytes in an integer register |
| `double` | two SSE registers | two SIMD registers | by reference |
| `long double` | x87: in memory, returned in `st(0)` and `st(1)`; binary128 (Android): in memory, returned through a hidden pointer | two SIMD registers | as `double` |

`_Atomic` complex types are rejected, and so are complex `_BitInt` and
`__int128`. There are no imaginary types; `1.0i` is a complex constant.

### Windows x64 (Microsoft calling convention, `target.ms_abi`)

Both x86_64 back ends switch to the Microsoft x64 convention on Windows
targets; everything is behind `target.ms_abi`, so Linux and Android code is
unchanged.

* Every argument takes one 8-byte slot by position: slots 0-3 travel in
  `rcx rdx r8 r9`, or `xmm0`-`xmm3` for floating values (an integer in slot 2
  uses `r8` even after two doubles); the rest go on the stack above the
  32-byte home area, which the caller always reserves. A variadic or
  unprototyped callee gets floating register arguments in both registers.
* Aggregates of 1, 2, 4 or 8 bytes are passed and returned as an integer of
  that size (in an integer register even when they hold floats). Every other
  aggregate, and `__int128`, is passed as a pointer to a 16-byte aligned copy
  the caller makes in its outgoing area. Other aggregate results use a hidden
  pointer in slot 0 (`rcx`), returned in `rax`; `__int128` results come back
  in `xmm0` (as mingw gcc and libgcc's `__divti3` etc. do).
* Bit-fields (`place_ms_bitfield` in `src/parse.c`, for C and C++) are laid out
  on `x86_64-windows` as Microsoft's compilers and mingw-w64 gcc do
  (`-mms-bitfields`, its default); `x86_64-windows-posix` keeps the System V
  layout of Linux, like every other target.
  * A bit-field takes a storage unit of its declared type, aligned as that
    type (or as `#pragma pack` and `packed` say). The next one shares the unit
    only if its type has the same size, whatever its signedness, and it fits.
  * Any other member starts after the whole unit, and the structure ends after
    it: `struct { int f:4; char buf[10]; }` has 16 bytes, not 12. This also
    holds in packed structures.
  * A bit-field of width 0 closes the unit and aligns what follows as its
    type, but only right after another bit-field; elsewhere it does nothing.
  * Unnamed bit-fields count for the alignment of the structure.
  * In a union a bit-field has the alignment of its type but only the bytes it
    needs, as in GCC. Clang for MSVC ignores the alignment there and counts
    the whole unit; the two differ for `union { char a:1; int b:3; }`.
  * A C++ bit-field wider than its type, which Microsoft's compilers reject,
    takes as many whole units as it needs. GCC agrees unless it is packed.
  * `__attribute__((gcc_struct))` and `__attribute__((ms_struct))` on a
    structure choose the layout, on every x86_64 target.
  * `tests/win/bitfield_check.sh` compares sizes, offsets, stored bytes and
    values read with mingw gcc's, for fixed and random structures.
* Callee-saved: `rbx rbp rdi rsi r12-r15`, `xmm6`-`xmm15` (all 128 bits). The
  direct backend pushes `rdi`/`rsi` (its scratch registers) in every frame.
  The IR emitter pushes the integer ones it uses and saves the xmm ones with
  `movups` in its frame; its fp pool is `xmm4` and `xmm6`-`xmm15` (a leaf
  also gets `xmm2`, `xmm3`), and its fp scratch is `xmm5` instead of `xmm15`.
* `va_list` is a `char *` walking the slots. A variadic definition (direct
  backend) spills `rcx rdx r8 r9` to the home area; `va_arg` reads 8 bytes,
  through the pointer for by-pointer types.
* No red zone; no GOT (all symbol addresses are `rip`-relative, `R_X86_64_PC32`,
  and calls `R_X86_64_PLT32`). Frames of 4096 bytes or more touch each page
  from the top in order (the direct backend patches the prologue's `sub` into
  a jump to a probe loop at the end of the function; the IR emitter loops in
  the prologue; both probe below rsp without moving it, see unwind
  information below), and `alloca`/VLAs probe each page as they grow.
* Unwind information. Every function that pushes, allocates stack or sets a
  frame pointer gets an UNWIND_INFO (version 1, not chained, and without a handler
  unless it has a table for C++ exceptions, see CXX.md) in
  `.xdata` and a RUNTIME_FUNCTION in `.pdata`; a true leaf (no rsp change, no
  nonvolatile register touched) gets none. Each back end records its prologue
  operations as it emits them (`win_unwind_op`, offset just past each
  instruction) and `win_unwind_emit` (codegen_common.c) encodes them in
  reverse order, choosing the SMALL/LARGE and FAR forms. The prologue holds
  only the described instructions, except stores that move neither rsp nor
  a nonvolatile register (home-slot spills before the pushes, the page probe,
  the probe jump), and its size stays under 255 bytes. Prologue shapes:
  * Direct backend: home-slot spills from rsp; `push rdi; push rsi; push rbp`
    (PUSH_NONVOL x3); `mov rbp, rsp` (SET_FPREG, frame register rbp, offset
    0); a 5-byte nop; `sub rsp, N` (ALLOC). So rbp points at the saved rbp,
    the return address is at rbp+24 and parameter slot s at rbp+32+8s
    (`MS_PARAM_BASE`). The frame offset is 0 so that the establisher frame
    Windows computes equals `__builtin_frame_address(0)`, which msvcrt's
    `_setjmp(buf, frame)` stores and its `longjmp` unwinds to. A frame of 4
    KiB or more patches the nop into a jump to a stub after the function
    that touches each page below rsp through r11 (rsp unchanged) and jumps
    back to the single `sub`. Epilogue: `lea rsp, [rbp+0]; pop rbp; pop rsi;
    pop rdi; ret` (`leave` is not a form the unwinder recognises).
  * IR emitter: the pushes of the used callee-saved registers (PUSH_NONVOL),
    for 4 KiB or more a probe loop through r11/rax below rsp, `sub rsp, N`
    (ALLOC), then `movups [rsp+off], xmmN` for xmm6-xmm15 (SAVE_XMM128, offset
    from the final rsp). No frame register (it compiles no alloca or VLA).
    Epilogue: the `movups` restores, `add rsp, N`, the pops in reverse, `ret`.
  Neither back end emits tail calls, so every epilogue ends in `ret`; body
  code that adjusts rsp (`sub/add rsp` around calls in the direct backend,
  VLA growth) runs only with the frame pointer set, and is never followed by
  pops and `ret`.
* Image-relative relocations. RUNTIME_FUNCTION fields and the RVA fields of
  UNWIND_INFO are image-relative, which ELF cannot express. The convention:
  an `R_X86_64_32` relocation inside a section named `.pdata` or `.xdata`
  means IMAGE_REL_AMD64_ADDR32NB, S + A - ImageBase, with no base
  relocation. The compiler makes them against section symbols (never the
  function's own symbol, which a weak or interposed definition could
  redirect). `tests/win/elf2coff.py` converts them to ADDR32NB for mingw's
  linker. One `.pdata`/`.xdata` pair per object: the linker does no section
  garbage collection, and a `.pdata` entry whose function's section was
  discarded (a COMDAT copy) gets begin = end = 0 and is dropped.
* PE linker: `.xdata` goes into `.rdata`; `.pdata` sections are merged into
  their own `.pdata` output section (4-byte aligned) after `.rdata`, the
  entries sorted by begin RVA and checked for overlaps, and the exception
  directory (data directory 3) points at them.
* `long double` has the format of double (`long_double_is_double`): both back
  ends treat it exactly as `double` (`fpk()` maps the kind), so the IR builds
  functions that use it. `long` is 4 bytes; the back ends take integer widths
  from `ty->size`.
* Tests: `tests/win/abi_check.sh` (andoc against mingw gcc in both directions
  at `-O0` and `-O2`, under Wine), `tests/win/c_tests.sh` (`tests/c` for
  Windows) and `tests/win/unwind_check.sh` (stack walks with
  `RtlVirtualUnwind`/`RtlCaptureStackBackTrace`, msvcrt `_setjmp`/`longjmp`
  through andoc frames, C++ exceptions from mingw g++ through andoc frames
  with every callee-saved register checked, and `check_unwind.py`, which
  compares objdump's decoding of every function's unwind codes with its
  prologue and epilogue instructions). `FUZZ_UNWIND=1 tests/win/fuzz.sh`
  also walks the stack of every fuzz program from random instructions. Until the PE linker exists they convert andoc's ELF objects with
  `tests/win/elf2coff.py` and link with mingw gcc (`objcopy -O pe-x86-64`
  mistranslates `R_X86_64_PC32`).

## Android specifics

* Shared objects must not have text relocations; must have `DT_HASH` or
  `DT_GNU_HASH` (we emit both); `DT_SONAME` should be set; segments aligned to
  64 KiB (works for 4 KiB and 16 KiB page devices).
* Extension modules for Chaquopy link against `libpython3.13.so`.
* Headers: Bionic headers from the NDK sysroot plus AndoC's own
  `include/` (`stddef.h`, `stdarg.h`, `stdbool.h`, `float.h`, `limits.h`, ...).
  Bionic headers expect Clang: AndoC defines `__clang__`-compatible feature
  macros where needed and implements `__has_builtin`, `__has_attribute`,
  `__has_feature`, `__has_extension`, `__has_include`.

## Debugging the optimizer

* **Bisect by level.** `ANDOC_OPT_LEVEL=0` compiles everything with the direct
  backend; `1` runs the IR without the level-2 passes; `2` runs everything. The
  variable overrides `-O` on the command line.
* **Switch off one pass.** `ANDOC_IR_VEC=0` disables both vectorizers;
  `ANDOC_IR_MEMFWD=0` disables redundant-load elimination and store forwarding;
  `ANDOC_IR_GVN=0` disables value numbering and redundant-branch folding;
  `ANDOC_IR_AGGR=0` keeps structs and unions by value on the direct backend;
  `ANDOC_IR_SROA=0` disables the splitting of slots; `-fno-strict-aliasing`
  disables type-based aliasing.
  In the register allocator, `ANDOC_RA_SINK=0`, `ANDOC_RA_ROT=0`,
  `ANDOC_RA_COPY=0` and `ANDOC_RA_COAL=0` disable copy sinking, rotation sinking,
  uses of copies and copy coalescing.
  `ANDOC_IR_TEST_NO_RA` skips the allocator and uses the locations already in
  the IR; it is a test hook for the unit tests, not for normal use.
* **See the IR.** `-fdump-ir` writes to stderr:
  * `; f: direct backend (reason)`: the builder refused `f`, and why.
  * `; f: emitter declined, direct backend`: the emitter refused `f` late.
  * `; f: dropped (no references left)`: a static function removed.
  * The optimized IR of each emitted function, one instruction per line, with
    `; loop depth N` on each block header. The outer vectorizer also prints the
    IR before its pass (`; before outer vectorization`).
  Example: the scalar remainder loop of a summing loop at `-O2`, after `sq` was
  inlined into it (the vector loop before it is elided):

  ```
  b2:  ; loop depth 4
    %11 = load.i32 s32 [%0 + %18*4]
    %12 = mul.i32 %11, %11
    %4 = add.i32 %4, %12
    %18 = add.i64 %18, 1
    cbr.slt.i64 %18, %19 -> b2, b3
  ```

* **See the register allocation.** `ANDOC_RA_DUMP=<function>` prints, for
  the function with that name, the IR after allocation with each vreg's
  location (`%3{r14}`: register number 14 of the target; `{s2}`: spill slot
  2; `{=}`: recomputed at its uses), then the first position of each
  block, then one line per allocated interval:

  ```
  ; %2: r3 X hint %-1 w 72/30 start 12 : [12,14] [15,17] [18,25] ...
  ```

  `r3` or `SPILL-1` (no register), `X` when it crosses a call, the vreg it
  prefers (`hint`), its spill weight as `num/len`, its first position and its
  ranges (at most 12 shown; positions as in the file comment of
  `src/ir_regalloc.c`). A vreg merged into another by copy coalescing has no
  line of its own; its representative's line covers both. The dump goes to
  stderr.
* **Verifier failures** are compiler bugs. The message names the function and
  the stage (`after ir_build`, `after ir_inline`, `after ir_optimize`, ...), so
  bisecting by level or by pass usually finds the first pass that broke it.
* **Compare against the reference.** A program that differs between `-O0` and
  `-O2` is the first thing to check. `tests/ir/*.sh` do this for targeted
  programs, and `tests/fuzz/run.sh` for random ones.

## Testing

* `tests/unit/` - per-module unit tests (C programs linked with the module),
  including the IR register allocator and emitters (`run.sh`).
* `tests/asm/` - `x86_64.sh` and `arm64.sh` compare the assembler with GNU as.
  `statements.sh` checks `asm` statements: error messages, that barriers cost
  nothing, and random programs (`statements.py`) against gcc.
* `tests/ir/` - IR backend differential tests. `build_check.sh` builds
  `tests/c/*.c` with `-fdump-ir` and fails on a crash or invalid IR;
  `opt_check.sh` compares `-O0` against `-O2` on targeted optimizer programs;
  `inline_check.sh` does the same for `tests/ir/inline/`; `vec_check.sh` for
  `tests/ir/vec/`; `atomic_check.sh` checks that atomic operations and thread-local
  variables stay in the IR, and their code; `vecloop_check.sh` for loops with intrinsics; `argregs_check.sh` checks call setup with arguments in
  argument registers (cycles, struct returns, indirect calls, variadic calls)
  against gcc. All run on x86_64 and, under `qemu-aarch64`, on aarch64.
* `tests/bench/cxx/` - small C++ programs, and `run.py`, which compares their run
  time, size and compile time with g++ (and with clang for `--arch aarch64`).
* `tests/cxx/eh/` - exceptions (`run.sh`), see docs/CXX.md.
* `tests/fuzz/` - `run.sh` generates random programs, compiles them with
  andoc (x86_64 `-O0/-O1/-O2`, aarch64 `-O1/-O2` under `qemu-aarch64`) and a
  reference compiler at `-O0`, and compares the outputs. Two kinds of program
  are generated for every seed (`FUZZ_MODE=plain|stress|both`): `gen.py`, many
  small functions of random expressions and control flow, and `gen_stress.py`,
  the **register-allocation / frame-layout stress mode**. A stress program has
  a few functions that keep 20-40 `long`/`int` values live across calls inside
  loops (most vregs spill) next to local arrays of a few hundred bytes up to
  tens of KiB (spill slots and array addresses land at large frame offsets,
  outside the immediate load/store forms). In the loops it does
  `p[idx] = v` / `v = p[idx]` with pointer, index and value all live (char,
  short, int, long, float, double elements; pointers re-pointed between
  arrays), calls with 10-19 arguments, struct-by-value arguments and results,
  variadic calls, function-pointer calls, and compares of live values against
  `0x80000000`, `INT64_MIN` and the addresses of globals and statics. It has
  no undefined behaviour and no unspecified evaluation order (calls are whole
  right sides, callees are pure, indexes are reduced modulo the array length;
  checked with `-fsanitize=undefined,address`). Its reference is gcc `-O0`
  natively for x86_64 and `aarch64-linux-gnu-gcc` under `qemu-aarch64` for
  aarch64. It exists because the plain programs never produced the pattern of
  the arm64 bug where a store whose value and index were both spilled at
  out-of-range frame offsets had its index in x17 overwritten by the load of
  the value; stress mode fails on that bug within the first few programs.
* `tests/c/` - C test programs compiled by andoc (`-c`) and linked/run with
  the host toolchain (x86_64 natively; aarch64 under `qemu-aarch64` with
  `aarch64-linux-gnu-gcc` for linking). This tests codegen independently of
  our linker.
* `tests/bitint/` - `run.sh` compiles random `_BitInt` programs and compares
  them with results computed by Python integers: expressions, conversions,
  constants and bit-fields (`gen.py`), and multiplication and division over
  operands that reach the corrections of long division (`divide.py`).
* `tests/abi/` - every case is built in two halves by andoc and by gcc, and
  all pairings must print the same. The `_BitInt` cases need gcc 14.
* `tests/link/` - our linker producing `.so`s loaded by host programs.
* `tests/ext/` - CPython extension modules built with andoc and imported by
  the host Python (x86_64 Linux) as the end-to-end check.
