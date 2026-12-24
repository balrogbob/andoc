# The assembler (`src/asm.c`, `src/asm_x86_64.c`)

It assembles `.s` and `.S` files, top-level `asm("...")` of C files and the
text of `asm` statements into the same `ObjFile` that the code generators
write. The syntax is that of GNU as, and so are the bytes. `src/asm.h` is the
interface; `asm.c` is the part all targets share, `asm_x86_64.c` and
`asm_arm64.c` know the instructions. A C file without `asm` never calls it.

## How it works

* **Statements.** `run()` takes one statement after the other from a stack of
  sources (file, `.include`, macro body, `.rept` body). Comments are removed
  there. A name with `:` is a label, with `=` an assignment, with a dot in
  front a directive (one table, `directives`), a macro if there is one with that
  name, else an instruction for the target's `insn()`.
* **Fragments.** The bytes of a section are a list of `Frag`s. Each has known
  bytes and then at most one part whose size is not known yet: a padding, an
  `.org`, a repeat count, a LEB128 number or a jump. A label is a fragment and
  an offset in it. `layout()` starts with short jumps and lets them grow until
  nothing changes. It moves addresses in the order in which gas does, because
  jumps and paddings that depend on each other have more than one solution.
* **When.** `asm_text()` and `asm_statement()` lay out and write their
  fragments before they return. A fixup whose symbol is not defined yet waits
  until `asm_finish()`, after all code of the file. A size (`.skip b - a`, a
  LEB128 number) cannot wait.
* **Expressions** are `sym - sub + add` with an optional modifier (`AsmExpr`).
  What does not fit that waits as a tree (`Expr`) until its symbols are known.
  The precedence is that of gas, which is not that of C: `* / % << >>`, then
  `| & ^ !`, then `+ -`, then comparisons (true is -1), `&&`, `||`.
* **Relocations** refer to the section where the name does not matter, as in
  gas: linkers may take a symbol away from a section symbol, not the reverse.
  Global and weak symbols, GOT and TLS entries and mergeable sections keep the
  name.

## x86_64

`x86_forms` and `evex_forms` have a line for each combination of operands,
prefix and opcode map, with the names and opcodes that share it. The top of the
file explains the letters. To add an instruction, add it to a line, and its bytes to
`tests/asm/x86_64_att.txt`. Both syntaxes are parsed into the same operands and
matched against the lines in order; the first that fits is the one gas takes.
Of two VEX encodings the shorter wins.

There are the integer, system, x87, MMX and SSE to SSE4.2 instructions, AES,
PCLMUL, SHA, GFNI, BMI, ADX, CET, UINTR, AVX, AVX2, FMA, FMA4, F16C, AVX-512 with
masks, broadcast and rounding (also FP16, BF16, VBMI, VNNI), AVX-VNNI, SM3, SM4.
`.intel_syntax noprefix` and `.att_syntax` switch the syntax. For Windows,
`.seh_*` writes the same tables as the code generators
(`win_unwind_emit`), `.rva` works in `.pdata` and `.xdata`, and the alignment
of `.comm` is a power of two.

## Differences from GNU as

* `.cfi_*` makes `.eh_frame` (`src/asm_cfi.c`), in an `asm` of a C file only with
  `-funwind-tables` or `-fexceptions`. There is no `.debug_frame`. A function with
  one of the rare directives `.cfi_personality_id`, `.cfi_val_encoded_addr`,
  `.cfi_llvm_def_aspace_cfa`, `.cfi_mte_tagged_frame`, `.cfi_fde_data`,
  `.cfi_inline_lsda` and `.cfi_label` gets no entry. `.file`, `.loc`, `.ident`, `.aeabi_attribute` and stabs are read and give nothing.
* `.symver`: object files and the linker of andoc have no versions. The name
  before `@@` is an alias. An undefined name with a version means the function
  without one, that is the C library's default version. Another version of a
  function that is defined here cannot be reached.
* Object files always say that the stack is not executable, whatever
  `.note.GNU-stack` in the source says.
* Not there: 16- and 32-bit code, AMX, APX (`%r16` to `%r31`), XOP, 3DNow!,
  Key Locker, the Xeon Phi instructions, `.secrel32`, `.seh_handler`. The message is
  "unknown instruction", "unknown register" or says so.
* A size that neither a suffix nor a register gives is 32 bits with a warning
  in AT&T syntax, as in gas, and an error in Intel syntax.
* The order flag `o` of `.section` (link order) is read and not kept. `.local x`
  gives no symbol if `x` is neither defined nor used.
* All instructions are always allowed: `.arch` and `-march` change nothing.

## `.S` files and top-level asm

`opt_pp_asm` puts the preprocessor into a mode for assembly: a `#` line that
is no directive is a comment, `$NAME` expands `NAME`, `##` may give several
tokens, `#` in a macro need not be followed by a parameter, quotes need not
match. `__ASSEMBLER__` is defined. The result goes through the text of `-E`,
which keeps blanks and line numbers.

`parse()` collects the top-level asm of a file in `top_asms`. It is assembled
before the functions; what it uses of the C code is resolved at the end.

## Tests

`tests/asm/x86_64.sh` needs only a C compiler. With GNU as installed it also
checks that the expected results are those of GNU as.

* `x86_64_att.txt`, `x86_64_intel.txt`: instructions with their bytes;
* `x86_64_core.s` (what all targets share), `x86_64_symbols.s`,
  `x86_64_operands.s`, `x86_64_jumps.s`: whole objects, compared as text
  (`x86_64_dump.c`) with the `.expect` files;
* `x86_64_errors.txt`: wrong input and a part of the message;
* `x86_64_run.c`, `.S`: a program with a `.S` file and top-level asm.

`tests/win/asm_check.sh` assembles what mingw-w64 gcc writes and lets C++ exceptions
pass through it. `tests/c/asm_toplevel.c` has data in top-level asm, for all
targets. `tests/driver/run.sh` has the options.
