# Component: linker

Files: `src/link.c`, `src/link_eh.c` (unwind tables), `src/link_str.c` (equal strings), `src/link_icf.c` (equal functions), `tests/link/` (shell script `tests/link/run.sh` and
its C sources).

Interface: `LinkOptions` and `link_main()` in `src/andoc.h`, using the
`obj.c` model and `elf_read_object` / `ar_read` / `elf_read_shared` (being
written by another agent at the same time: code against the header; to
test before they exist, you may temporarily write a minimal private reader
— but delete it before you finish if the real one exists by then). Read
`docs/DESIGN.md`, `src/andoc.h`, `src/obj.c` and `docs/components/elf.md`
first. Do not include `<elf.h>`; define the structures and constants you
need as static types in `link.c`.

`link_main` produces an ELF64 `ET_DYN` file: a shared object (`-shared`)
or a position-independent executable, for x86_64 or aarch64 (taken from
the input objects' machine; mixing is an error). The output must load with
glibc's `ld.so` and Android's Bionic linker (Android 7 / API 24 and newer).

## Input resolution

* Inputs in command-line order: `.o` files (always loaded), `.a` archives
  (load a member only when it defines a currently undefined symbol;
  iterate until no new members are pulled — i.e. behave like
  `--start-group` over each single archive), shared libraries (`.so`,
  `.so.N`) and `-lfoo` (search `lib_paths` for `libfoo.so`, then
  `libfoo.a`). A shared library contributes `DT_NEEDED` (its soname) and
  the set of symbols it defines. A file that is a text linker script
  (`GROUP ( ... )`, `INPUT(...)`, `AS_NEEDED(...)`, as in glibc's
  `libc.so`) is parsed: its listed files are inputs (paths relative to the
  sysroot as written).
* Symbol resolution: strong definition beats weak; two strong definitions
  of a global is an error ("multiple definition of 'x'"); common symbols
  merge (largest size, largest alignment) and are allocated in `.bss`
  unless a real definition exists; undefined weak symbols that nobody
  defines resolve to 0. COMDAT groups (signature recorded by
  elf_read_object in `ObjSection.link_data`): keep only the first group with
  a given signature.
* Strings (`merge_strings`): of the sections with `SHF_MERGE|SHF_STRINGS`,
  one-byte characters and no alignment, equal strings are kept once, and those
  that no symbol names are dropped. A section with a relocation against its
  section symbol, or a symbol for more than one string, is left as it is.
* Equal functions (`fold_functions`, ELF only): of functions that are alone in a
  `.text.NAME` section, those with the same bytes, relocations, `.eh_frame` entry
  and table of handlers are kept once. A reference to another function counts as
  the same if the two are equal: all start in one class per hash, and classes are
  split until nothing changes. A function whose address is used, other than in a
  vtable, or that is exported becomes a jump to the kept one, so that different
  functions have different addresses; one of at most 32 bytes stays as it is.
  `--icf=none` turns it off.
* Undefined symbols: for shared objects, symbols not defined anywhere stay
  undefined and are resolved by the dynamic linker (unless `no_undefined`:
  then error, except weak). For executables, an undefined non-weak symbol
  that no shared library provides is an error listing the symbol and the
  object that referenced it.

## Layout

Program headers: `PT_PHDR` (executables), `PT_INTERP` (executables:
`dynamic_linker`, default `/system/bin/linker64` when the output is for
Android, `/lib64/ld-linux-x86-64.so.2` / `/lib/ld-linux-aarch64.so.1` for
Linux — decide by `target.os`), `PT_LOAD` segments (R: headers,
`.dynsym` ... `.rodata`, `.eh_frame`; RX: `.text`, `.plt`; RW: relro part
(`.init_array`, `.fini_array`, `.data.rel.ro`, `.dynamic`, `.got`) then
`.got.plt`, `.data`, `.bss`), `PT_DYNAMIC`, `PT_TLS` (if `.tdata`/`.tbss`),
`PT_GNU_RELRO`, `PT_GNU_STACK` (RW, not executable), and `PT_GNU_EH_FRAME`
when there are unwind tables (`src/link_eh.c`; docs/CXX.md has the rule).
Every `PT_LOAD` must have `p_offset % page_size == p_vaddr % page_size`;
start each segment on a new `page_size` boundary in the address space
(default 64 KiB: this keeps the output valid on 4 KiB- and 16 KiB-page
Android devices). Base address 0. Keep file size small: don't pad the file
with page-size gaps; only the *addresses* need the alignment (offset
congruence), as lld does.

Merge input sections by name into output sections (`.text*` -> `.text`,
`.rodata*` -> `.rodata`, `.data.rel.ro*` -> `.data.rel.ro`, `.data*` ->
`.data`, `.bss*` + commons -> `.bss`, `.tdata*` -> `.tdata`, `.tbss*` ->
`.tbss`, `.init_array*` -> `.init_array` (sorted by the numeric priority
suffix, unsuffixed last), `.fini_array*` likewise, unknown allocated
sections kept by name, non-alloc sections dropped except as needed, plus
`__start_SECNAME` / `__stop_SECNAME` symbols for sections whose names are C
identifiers when referenced). Define `_DYNAMIC`, `_GLOBAL_OFFSET_TABLE_`,
`__ehdr_start`, `__dso_handle` (hidden, in .data, if referenced and not
defined), `_end`, `_edata`, `__bss_start`, `__init_array_start/end`,
`__fini_array_start/end` (hidden) when referenced.

## Dynamic linking

* `.dynsym`/`.dynstr`: for shared objects, every defined global/weak symbol
  with default or protected visibility (subject to `version_script`
  `global:`/`local:` patterns with `*` wildcards; `local:` hides), plus every
  undefined symbol referenced. For executables: undefined symbols plus,
  with `export_dynamic`, defined ones.
* `.hash` (SysV) **and** `.gnu.hash` (both, for old and new loaders), with
  dynsym ordered as `.gnu.hash` requires (undefined first, then hashed
  defined symbols sorted by bucket).
* `.dynamic`: `DT_NEEDED` per used shared library (all of them unless
  `as_needed`), `DT_SONAME`, `DT_RUNPATH`, `DT_HASH`, `DT_GNU_HASH`,
  `DT_STRTAB`, `DT_SYMTAB`, `DT_STRSZ`, `DT_SYMENT`, `DT_RELA`,
  `DT_RELASZ`, `DT_RELAENT`, `DT_RELACOUNT`, `DT_JMPREL`, `DT_PLTRELSZ`,
  `DT_PLTREL` (= `DT_RELA`), `DT_PLTGOT`, `DT_INIT_ARRAY(SZ)`,
  `DT_FINI_ARRAY(SZ)`, `DT_FLAGS` (`DF_BIND_NOW` not required;
  `DF_SYMBOLIC` with `-Bsymbolic`), `DT_FLAGS_1` (`DF_1_PIE` for
  executables, `DF_1_NOW` optional), `DT_DEBUG` (executables), `DT_NULL`.
  Never `DT_TEXTREL`: Android refuses text relocations, so a relocation
  that would need one is an error naming the symbol and section
  ("recompile with -fPIC").
* Preemptible symbol = defined in this output with default visibility and
  the output is shared and not `-Bsymbolic`, or not defined here at all.
  Non-preemptible defined symbols are bound at link time.
* Relocation processing (x86_64): `R_X86_64_PC32/PLT32` (to a PLT entry if
  the target is preemptible function, else direct), `GOTPCREL`,
  `GOTPCRELX`, `REX_GOTPCRELX` (GOT entry; you may relax non-preemptible
  to `lea` but don't have to), `R_X86_64_64` in writable sections
  (`RELATIVE` dynamic reloc if non-preemptible, else `R_X86_64_64` against
  the dynsym symbol), `R_X86_64_32/32S` (only allowed in executables... we
  are always PIC: error), `PC64`, `GOTOFF64`, `GOTPC32`, `SIZE32/64`,
  `TLSGD` (allocate a GOT pair with `DTPMOD64` + `DTPOFF64` dynamic relocs;
  relaxation to LE not needed), `TLSLD`, `DTPOFF32/64`, `GOTTPOFF`
  (`TPOFF64` dyn reloc), `TPOFF32` (executables only). aarch64:
  `ABS64`, `PREL32/64`, `ADR_PREL_PG_HI21`, `ADD_ABS_LO12_NC`,
  `LDST8/16/32/64/128_ABS_LO12_NC`, `CALL26`/`JUMP26` (PLT for
  preemptible or undefined; also undefined weak -> branch to next
  instruction), `CONDBR19`, `ADR_GOT_PAGE`, `LD64_GOT_LO12_NC`, `TLSDESC_*`
  (GOT pair with an `R_AARCH64_TLSDESC` dynamic reloc in `.rela.plt` or
  `.rela.dyn` — Bionic supports TLSDESC from API 29; on older API levels it
  is fine to keep generating it), `TLS_TPREL64` etc. Dynamic relocs in
  `.rela.dyn` (RELATIVE ones first, counted in `DT_RELACOUNT`), PLT relocs
  (`JUMP_SLOT`) in `.rela.plt`.
* Relocations that only assembly files have (aarch64): `LD_PREL_LO19`,
  `GOT_LD_PREL19`, `LD64_GOTPAGE_LO15`, the local-exec `ADD_TPREL_LO12`,
  `MOVW_TPREL_*` and `LDST*_TPREL_LO12*`. `CONDBR19` and `TSTBR14` go through the
  PLT for a preemptible target. `MOVW_UABS_*`/`MOVW_SABS_*` are an error, as
  the output is always PIC. Not there: `MOVW_PREL_*`, `PREL16` and the
  traditional `TLSGD`/`TLSLD` models of aarch64 (gcc and clang use TLSDESC).
* The TLS segment starts at a multiple of the larger alignment of `.tdata` and
  `.tbss`, because local-exec offsets are counted from its aligned start.
* PLT: x86_64 standard lazy PLT (`.plt` with PLT0 pushing GOT[1] and
  jumping to GOT[2]; entries `jmp *GOT(%rip); push n; jmp PLT0`, `.got.plt`
  with GOT[0] = `_DYNAMIC`); aarch64 standard PLT0 + 16-byte entries
  (`adrp x16, GOT; ldr x17, [x16, #off]; add x16, x16, #off; br x17`).
  Lazy binding is fine with both glibc and Bionic (Bionic binds eagerly).
* `.got` entries for non-preemptible symbols get `RELATIVE` relocs; for
  preemptible ones `GLOB_DAT`.
* Copy relocations: not needed (we always produce PIC; an executable that
  references a shared library's data object uses the GOT... but if a
  non-PIC gcc object in the input references data via an absolute or
  PC-relative relocation, emit an error).
* Executables: entry = `entry` (default `_start`), `PT_INTERP`,
  `DT_FLAGS_1 = DF_1_PIE`.
* `-s` strips `.symtab`; otherwise emit `.symtab`/`.strtab` with all symbols
  (debugging aid). Emit section headers (`.shstrtab`).

Write the output to a temp file next to `output`, `chmod 0755`, then
rename.

## Tests (`tests/link/run.sh`)

Use the host compilers to make the inputs (`cc -c -fPIC`; for aarch64
`aarch64-linux-gnu-gcc -c -fPIC`), link with andoc's linker through a
small test driver `tests/link/ldtest.c` of yours (compile it together with
`src/link.c src/link_eh.c src/link_str.c src/link_icf.c src/elf_read.c src/elf_write.c src/util.c src/obj.c
src/target.c` and stubs `tests/link/stubs.c`; it parses a few ld-style
flags into `LinkOptions` and calls `link_main`), then check:

1. A shared library with functions, data, bss, a pointer table in data
   (RELATIVE relocs), a call to libc's `strlen` (PLT), a use of libc's
   `stderr` (GOT), a constructor, a TLS variable, a weak undefined
   reference, `-soname`: loaded by a host program built with `cc main.c
   -L. -lx` / `dlopen` — run it (x86_64 natively; aarch64 with
   `qemu-aarch64 -L /usr/aarch64-linux-gnu`) and compare output.
   `readelf -d -r --dyn-syms -l` shows no `TEXTREL`, has `HASH` and
   `GNU_HASH`, `GNU_STACK` RW.
2. Same library linked from an archive of its objects (`ar rcs`).
3. A PIE executable: link `Scrt1.o crti.o main.o crtn.o
   -L/usr/lib/x86_64-linux-gnu -lc` (glibc's `libc.so` linker script
   resolution) with `-dynamic-linker /lib64/ld-linux-x86-64.so.2`, run it.
4. A Python extension module: `cc -c -fPIC -I/usr/include/python3.13
   tests/link/spam.c` (a tiny module of yours using `PyModuleDef`,
   `PyArg_ParseTuple`, `PyLong_FromLong`, `PyUnicode_FromString`), link it
   with our linker as `spam.cpython-313-x86_64-linux-gnu.so` (do not link
   libpython: undefined Py* symbols are resolved at import time) and import
   it with `python3.13 -c "import spam; ..."`.
