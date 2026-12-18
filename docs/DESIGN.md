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
  --codegen_{x86_64,arm64}.c--> ObjFile --elf_write.c--> foo.o
foo.o ... libfoo.a ... libc.so --elf_read.c--> ObjFiles/SharedLibs --link.c--> foo.so
```

All shared data structures and interfaces are in `src/andoc.h`. Each `.c`
file is one module; module-private helpers are `static`.

| Module | Responsibility |
| --- | --- |
| `util.c` | strings, `ByteBuf`, `HashMap`, diagnostics |
| `target.c` | target triple parsing, per-target properties |
| `tokenize.c` | source to tokens, string/char/number literals |
| `preprocess.c` | full C preprocessor with GNU/Clang extensions, predefined macros |
| `type.c` | types, `add_type`, usual arithmetic conversions |
| `parse.c` | recursive-descent parser, constant folding, initializers, builtins |
| `codegen_common.c` | backend dispatch, global data emission |
| `codegen_x86_64.c` | SysV AMD64 code generation straight to machine code |
| `codegen_arm64.c` | AAPCS64 code generation straight to machine code |
| `obj.c` | in-memory object file model |
| `elf_write.c` | `ObjFile` to ELF64 relocatable object |
| `elf_read.c` | ELF relocatable/shared object and `ar` archive reading |
| `link.c` | static linker: shared objects and PIE executables |
| `main.c` | gcc-compatible driver |

## Code generation model

Both backends are deliberately simple "stack machine" code generators in the
style of chibicc: an expression's value ends up in the primary register
(`rax`/`xmm0` on x86_64, `x0`/`d0` on aarch64); temporaries are pushed on the
machine stack. They emit bytes directly into `.text` of an `ObjFile`, keeping a
per-function label table and fixing up local branches themselves; references
to symbols become relocations.

Position-independent code rules (both targets, all output is PIC):

* A call to a function: `call foo@PLT` (`R_X86_64_PLT32`) / `bl foo`
  (`R_AARCH64_CALL26`). The linker routes it through the PLT when the symbol
  is preemptible or undefined.
* Address of a symbol that is `static` or hidden, or a string literal:
  `lea foo(%rip)` (`R_X86_64_PC32`) / `adrp`+`add`
  (`R_AARCH64_ADR_PREL_PG_HI21` + `R_AARCH64_ADD_ABS_LO12_NC`).
* Address of any other (preemptible) symbol: load from the GOT,
  `mov foo@GOTPCREL(%rip)` (`R_X86_64_REX_GOTPCRELX`) / `adrp`+`ldr`
  (`R_AARCH64_ADR_GOT_PAGE` + `R_AARCH64_LD64_GOT_LO12_NC`).
* Pointers inside initialized data: `R_X86_64_64` / `R_AARCH64_ABS64`; the
  linker turns them into `RELATIVE` or `GLOB_DAT`-style dynamic relocations.
* Thread-local variables: general-dynamic model. x86_64: `TLSGD` +
  `__tls_get_addr`. aarch64: TLS descriptors (`TLSDESC_*`).

Every function emitted: frame pointer kept (`rbp` / `x29`), so the code is
debuggable and `__builtin_frame_address` works. 16-byte stack alignment at
calls. Unreferenced `static`/`inline` functions are not emitted (headers
define hundreds of them and some call functions that do not exist on older
Android versions).

## ABI notes

* LP64 on both targets: `int` 4, `long` 8, pointers 8.
* `char` is unsigned on aarch64, signed on x86_64.
* `long double` is 16 bytes. Android (both arches) and aarch64 Linux use IEEE
  binary128; x86_64 Linux uses x87 80-bit. Arithmetic on binary128 is done by
  calls to the compiler-rt/libgcc soft-float routines (`__addtf3`, ...), which
  AndoC provides in its runtime library `libandoc_rt.a`, linked into every
  output.
* `va_list`: x86_64 `struct { unsigned gp_offset, fp_offset; void *overflow_arg_area, *reg_save_area; }[1]`;
  aarch64 `struct { void *__stack, *__gr_top, *__vr_top; int __gr_offs, __vr_offs; }`.
* Struct passing/returning follows the psABI classification (x86_64:
  INTEGER/SSE eightbytes, memory for > 16 bytes; aarch64: HFAs in SIMD
  registers, composites <= 16 bytes in general registers, larger ones by
  reference, returns > 16 bytes through `x8`).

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

## Testing

* `tests/unit/` - per-module unit tests (C programs linked with the module).
* `tests/c/` - C test programs compiled by andoc (`-c`) and linked/run with
  the host toolchain (x86_64 natively; aarch64 under `qemu-aarch64` with
  `aarch64-linux-gnu-gcc` for linking). This tests codegen independently of
  our linker.
* `tests/link/` - our linker producing `.so`s loaded by host programs.
* `tests/ext/` - CPython extension modules built with andoc and imported by
  the host Python (x86_64 Linux) as the end-to-end check.
