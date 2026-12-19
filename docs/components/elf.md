# Component: ELF object I/O and archives

Files: `src/elf_write.c`, `src/elf_read.c`, `tests/unit/test_elf.c`.

Interface: the `elf_write.c / elf_read.c` section and the `obj.c` section of
`src/andoc.h`. Read `docs/DESIGN.md`, `src/andoc.h` and `src/obj.c` first.
Do not include `<elf.h>` (it is not available everywhere we build): define
the ELF64 structures and constants you need yourself, as static types in your
files (use the values from the System V gABI and the x86_64/AArch64
psABIs).

## elf_write.c: `elf_write_object(ObjFile *o, char *path)`

Writes an ELF64 little-endian `ET_REL` file for `o->machine`
(`EM_X86_64`/`EM_AARCH64`, `EI_OSABI` = `ELFOSABI_NONE`) that GNU `ld`,
`lld`, `readelf`, `objdump` and our own `elf_read_object` accept.

* Sections: a null section, every `ObjSection` in order (`SHT_PROGBITS`,
  `SHT_NOBITS`, `SHT_INIT_ARRAY`, `SHT_FINI_ARRAY`, `SHT_NOTE`; flags from
  `flags`, `sh_addralign` from `align`, `sh_entsize` from `entsize`), one
  `SHT_RELA` section `.rela<name>` (flag `SHF_INFO_LINK`, `sh_info` = target
  section index, `sh_link` = symtab, entsize 24) for every section with
  relocations, `.symtab`, `.strtab`, `.shstrtab`, and an empty
  `.note.GNU-stack` section (marks the stack non-executable).
* Symbol table: null symbol, an `STT_FILE` symbol with the file name, one
  `STT_SECTION` symbol per section, then all `SB_LOCAL` symbols, then the
  rest (`sh_info` = index of the first non-local). Undefined symbols get
  `SHN_UNDEF`, common symbols `SHN_COMMON` (`st_value` = alignment),
  absolute ones `SHN_ABS`. Visibility goes in `st_other`. `ST_TLS` ->
  `STT_TLS`. Local symbols named `.L...` may be kept (assemblers drop them,
  but keeping them is fine as long as relocations against them work).
  Never emit two non-local symbols with the same name.
* Relocations: `r_info = (symindex << 32) | type`, explicit addend.
* `path` "-" writes to stdout. Write via a temp file + rename so an
  interrupted compile never leaves a truncated `.o`.

## elf_read.c

`elf_read_object(name, data, len)`: parse an ELF64 LE `ET_REL` file (ours,
or produced by gcc/clang/`as`) into an `ObjFile`: sections (skip
`SHT_NULL`, `SHT_SYMTAB`, `SHT_STRTAB`, `SHT_RELA`, `SHT_REL` (error: REL is
not used on these targets), `SHT_GROUP` (COMDAT groups: keep the member
sections and record the group signature so the linker can discard
duplicate groups — add a static helper and store the signature in
`ObjSection.link_data` as a `char*`; document it in your report), and
`.note.GNU-stack`/`SHT_LLVM_ADDRSIG`/`.comment` can be dropped), symbols
(name, section, value, size, bind, type, visibility, common, abs; section
symbols become local symbols that point at their section), and
relocations attached to their target section with symbol pointers.
Reject (return NULL with a message on stderr) files that are not ELF64
LE relocatable x86_64/aarch64 objects. Keep `SHF_MERGE|SHF_STRINGS` sections
as they are (no merging needed). `.eh_frame` sections from gcc objects:
keep them (the linker may drop or pass them through).

`ar_read(data, len, members)`: System V/GNU `ar` format: global header
`!<arch>\n`, 60-byte member headers, GNU long-name table `//`, symbol
tables `/` and `/SYM64/` (skip them: return only real members), BSD
`#1/NNN` long names, names ending in `/`, 2-byte alignment padding. Thin
archives (`!<thin>\n`): error message, return -1.

`ar_write(path, members, n)`: write a GNU-format archive with a `/` symbol
index listing the defined global symbols of every member that is an ELF
object (parse with `elf_read_object`), long names in `//`, deterministic
headers (mtime 0, uid/gid 0, mode 644).

`elf_read_shared(path, data, len)`: parse an ELF64 `ET_DYN` file using the
section headers if present, else the dynamic segment (`PT_DYNAMIC`,
`DT_SYMTAB`, `DT_STRTAB`, `DT_HASH`/`DT_GNU_HASH` to find the symbol
count). Return its `DT_SONAME` (or the basename of path) and the names of
all *defined* global/weak dynamic symbols (`st_shndx != SHN_UNDEF`); for
versioned symbols just the bare name. Also used for Android's stub `.so`
files in the NDK sysroot and for real device libraries (`/system/lib64`).
Linker scripts (text files like glibc's `libc.so`): return NULL; the
linker deals with them.

## Tests

`tests/unit/test_elf.c` (build: `cc -std=c11 -Isrc -o /tmp/test_elf
tests/unit/test_elf.c src/elf_write.c src/elf_read.c src/util.c src/obj.c
src/target.c` plus a stub file `tests/unit/elf_stubs.c` of yours for any
other symbol util.c needs, e.g. `get_input_files`):

1. Build an `ObjFile` by hand for x86_64 with a `.text` holding a tiny
   function `int answer(void) { return magic + 42; }` hand-assembled
   (`mov magic(%rip), %eax` via `R_X86_64_PC32`; `add $42, %eax; ret`), a
   `.data` with a pointer to `answer` (`R_X86_64_64`), a `.bss` var, a
   `.rodata` string; write it, check `readelf -a` runs cleanly, link it into
   a program with `cc main.c obj.o` (a C `main` that calls `answer` with
   `magic` defined in main.c) and run it. Same for aarch64 with
   `aarch64-linux-gnu-gcc` and `qemu-aarch64 -L /usr/aarch64-linux-gnu`.
   Also link with `-shared` into a `.so` with `cc -shared` (no text
   relocations => it must use the GOT for `magic`: use
   `R_X86_64_REX_GOTPCRELX` in that variant).
2. Round trip: read gcc-compiled objects (`cc -c -O2` of a C file with
   functions, data, bss, common symbols, weak symbols, hidden symbols, TLS,
   constructors, a COMDAT group if `-ffunction-sections`...) with
   `elf_read_object`, write them back with `elf_write_object`, and link
   the rewritten objects with `cc` into a working program.
3. `ar_write` an archive of two objects, check `ar t` and `nm -s` list the
   members and the index, and that `cc main.o libx.a` links. `ar_read` a
   system archive (e.g. `/usr/lib/x86_64-linux-gnu/libc_nonshared.a`).
4. `elf_read_shared` on `/lib/x86_64-linux-gnu/libc.so.6` (must find
   `printf`, `malloc`, soname `libc.so.6`) and on
   `/usr/aarch64-linux-gnu/lib/libc.so.6`.
