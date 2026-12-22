# The aarch64 encoder (`src/asm_arm64.c`)

`src/asm.c` reads statements, labels and directives. It gives an instruction,
as mnemonic and operand text, to the encoder of the target through the
functions of `src/asm.h`. This file is about the encoder for aarch64.

## How it works

* `split()` turns the operand text into operands: register, vector, vector
  element, register list, memory operand, shift or extension; all else stays
  text until something asks for a number or an expression.
* `asm_arm64_insns.h` has one row for each form of an instruction: the opcode
  and two letters per operand, for the kind of operand and its place in the
  instruction. The rows of a mnemonic are tried in order. If none fits, the
  message is that of the row which got furthest.
* Families whose names are made of parts (LSE atomics, `cpy*`/`set*`,
  `ld1` to `st4`, `b.cond`, `sys` and its aliases) are functions, not rows.
* `asm_arm64_sys.h` has the names of the system registers. The form
  `s3_0_c1_c0_1` works for any other.
* The table of rows is hashed at the first instruction, so a C file without
  assembly pays nothing.

Where an instruction has more than one encoding, or a form is an alias, GNU as
decides: the bytes are the same as its bytes.

## What is supported

* All of base A64 with its aliases, floating point and Advanced SIMD, and the
  extensions: CRC32, LSE and LSE128, RDM, FP16, FHM, DotProd, AES, PMULL, SHA1,
  SHA2, SHA3, SHA512, SM3, SM4, FCMA, JSCVT, LRCPC and LRCPC2, FlagM, PAuth, BTI, MTE,
  RNG, SSBS, SB, BF16, I8MM, LS64, MOPS, CSSC, TME, WFxT, RAS.
  All are always on: `.arch`, `.cpu` and `.arch_extension` are read and have no
  effect.
* `ldr x0, =value` with literal pools (`.ltorg`, `.pool`, end of the section).
  A constant that `movz` or `movn` can load becomes that instruction.
* `.req`, `.unreq`, `.inst`, `.word`, `.xword`, `.dword`, `.tlsdesccall`.
  `.variant_pcs` is ignored.
* The operators `:lo12:`, `:got:`, `:got_lo12:`, `:gotpage_lo15:`, `:pg_hi21:`,
  `:pg_hi21_nc:`, `:abs_g*:`, `:prel_g*:`, `:tprel_*:`, `:dtprel_*:`,
  `:gottprel*:`, `:tlsdesc*:`, `:tlsgd*:` and `:tlsldm*:`.

## What is not

* SVE, SVE2 and SME. The message says so.
* RCpc3 pairs (`ldiapp`, `stilp`), `rcw*`, `mrrs`/`msrr`, `rprfm`, `gcsstr`,
  `gcssttr`, `gcspushx`, `gcspopx`, `gcspopcx`, and the extensions of 2024 (FP8, LUT, CPA, FAMINMAX,
  PAuth_LR). Trace, BRBE and new PMU registers have no names here.
* Mapping symbols (`$x`, `$d`) are not written. Disassemblers show the data
  of a literal pool as instructions; nothing else needs them.
* A branch, `adr` or literal load in one section that does not reach its target is an
  error, as in GNU as. No jump is made longer.

## Tests

`tests/asm/arm64.sh` needs only a C compiler:

* `arm64_insns.txt`: about 4900 instructions, one for each combination of
  mnemonic and kinds of operands, with their bytes;
* `arm64_errors.txt`: wrong input and a part of the expected message;
* `arm64_data.s`: relocations, literal pools, `.req`, macros, symbol
  differences; `arm64_data.expect` is the resulting object as text;
* `arm64_run.c` and `arm64_run.s`: a program, linked by andoc and by gcc.

With `aarch64-linux-gnu-as` installed, the script also checks that the expected
bytes are still those of GNU as. The program needs `qemu-aarch64`.
To add an instruction, put its row into the table and a line into `arm64_insns.txt`.
