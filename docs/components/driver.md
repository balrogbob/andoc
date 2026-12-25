# Component: driver, compiler headers and archiver

Files: `src/main.c`, `include/*.h` (AndoC's own standard headers),
`tests/driver/run.sh`.

Interface: everything in `src/andoc.h`; `main.c` is the only file with
`main()`. Read `docs/DESIGN.md`, `src/andoc.h` and the other specs in this
directory (skim) first. The other modules are being written at the same
time: write `main.c` against the header; compile it alone with
`cc -std=c11 -Wall -Wno-switch -Isrc -c src/main.c -o /tmp/main.o`.

## Personalities

`andoc` decides its mode from `argv[0]`'s basename and the first argument:

* `andoc ld ...` or a basename ending in `ld` / `ld.lld`: ld-style linker
  (flags below).
* `andoc ar ...` / basename ending in `ar`: archiver (`r c s u v t x d q`
  operation letters with or without `-`, e.g. `ar rcs libx.a a.o b.o`, `ar t
  libx.a`, `ar x libx.a`), using `ar_read`/`ar_write`.
* `andoc ranlib x.a` / basename ending in `ranlib`: rewrite the archive with
  an index.
* basename like `aarch64-linux-android24-andoc`, `x86_64-linux-android-cc`:
  the prefix before the last `-` is a target triple.
* Otherwise `cc` mode.

## cc mode (gcc-compatible)

Accept and implement:

* `-c`, `-E`, `-S` (error: "-S is not supported: andoc writes machine code
  directly"), `-o FILE`, `-fsyntax-only`, `-x c` / `-x none` /
  `-x assembler` / `-x assembler-with-cpp`, `-` (stdin), `-v` (print version, target, include
  search list to stderr), `--version` (build systems, meson above all, read
  the first line: the word "clang" and the version of Clang come before
  andoc's), `-dumpversion` (print `12.0.0`),
  `-dumpmachine` (print the target triple without API level, e.g.
  `aarch64-linux-android`), `-print-search-dirs`,
  `-print-file-name=X`, `-print-prog-name=X`, `-print-libgcc-file-name`,
  `-###` (print commands), `--help`, `-E -P` (preprocess without line
  markers), `-E -dM` / `-dM` (print the `#define` lines of the macros in
  effect, sorted by name, as gcc's `-dM` does; `-dM` implies `-E`).
* `-I`, `-iquote`, `-isystem`, `-idirafter`, `-include FILE` (prepend
  `#include "FILE"`), `-imacros`, `-D NAME[=VAL]`, `-U`, `-nostdinc`,
  `--sysroot=DIR` / `--sysroot DIR`, `-isysroot`, `-std=*` (c89/c90/gnu89
  set `__STRICT_ANSI__` for c89/c99/c11/c17 (non-gnu) and `__STDC_VERSION__`
  accordingly: c99 -> 199901L, c11/c17/gnu11/gnu17 -> 201112L / 201710L,
  c2x/c23 -> 202311L, c89/c90/gnu89 undefined), `-ansi`, `-pedantic*`.
* `-O*`, `-g*`, `-W*` (ignored; except `-Werror=implicit-function-declaration`
  is noted but not enforced), `-w` (`opt_quiet_warnings`), `-f*`:
  `-fcommon`/`-fno-common` (`opt_fcommon`), `-fvisibility=hidden|default`
  (`opt_visibility_hidden`, C and C++), `-fvisibility-inlines-hidden` (C++),
  `-fPIC -fpic -fPIE -fpie -fno-*` ...
  everything else accepted and ignored. `-m*` ignored (except
  `-m32`: error). `-march=*`, `-mtune=*` ignored. `-pthread` (defines
  `_REENTRANT`; on Linux links `-lpthread`, nothing on Android).
  `-M -MM -MD -MMD -MF FILE -MT T -MQ T -MP`: write make-style dependency
  files using `included_files` (`-MM`/`-MMD` exclude system headers, i.e.
  files found via system include dirs). `-M`/`-MM` with `-o FILE` write the
  rule to FILE (no object is produced).
* C++: `.cc .cpp .cxx .c++ .C .ii` and `-x c++`; as `andoc++` (or with
  `--driver-mode=g++`, for where the program has one name only) also `.c`, and
  links add andoc's C++ library as g++'s do. `-std=c++11` to `c++20` (the
  library works from C++11 on), `c++23` counts as C++20. `-lstdc++`, `-lc++`,
  `-lsupc++`, `-lgcc_s` and `-lgcc_eh` stand for andoc's own archives, which
  are static and whose symbols stay out of a shared object's dynamic table;
  `-stdlib=*`, `-static-libstdc++` and `-static-libgcc` therefore change
  nothing.
* With `-Werror=unknown-warning-option`, which meson passes when it asks
  whether an option exists, `-f`, `-m` and `-W` options that andoc does not
  act on are errors (`known_option`). Otherwise a project would take the
  silence about `-mavx512f` for support. `-Wl,--fatal-warnings` does the same
  for linker options.
* `-Wp,OPTS`: the list is split at commas. `-D`, `-U`, `-I` (attached or as
  the next item) work as their cc options; `-MD FILE` / `-MMD FILE` set
  `-MD`/`-MMD` with that dependency file; `-MF FILE` and `-MP` likewise.
  Any other item is ignored with a warning.
* `-Wa,OPTS` and `-Xassembler OPT`: `-I DIR` for `.include` and `.incbin`,
  and `--defsym NAME=VALUE`. Other options of GNU as are accepted without a word:
  they ask for what andoc does anyway (`--noexecstack`), or change nothing.
* Search directories given by `-I`, `-iquote`, `-isystem` and `-idirafter`
  lose their trailing slashes (`-I/usr/include/` is listed as
  `/usr/include`), so `-v` output and system-header detection agree with gcc.
* `--target=T`, `-target T`, `-mandroid`? no. Defaults to the triple in the
  program name, else the host (`target_set_host_default`); for `andoc.exe`
  that is `x86_64-windows`, also on Windows for arm64.
* On a Windows host, `\` separates directories like `/`, and `C:...` is an
  absolute path. Use `last_path_sep`, `is_path_sep` and `is_absolute_path`
  (util.c) instead of looking for `/`. `tests/win/host_check.sh` checks it.
* Linking: `-shared`, `-static` (accepted with `-shared`, where it only
  prefers static libraries; for an executable the error "static linking is
  not supported" is kept), `-pie`, `-no-pie` (ignored: always PIE),
  `-rdynamic`, `-s`, `-L`, `-l` (keep position among inputs), `-Wl,a,b,c`,
  `-Xlinker x`, `-nostdlib`, `-nostartfiles`, `-nodefaultlibs`, `-u SYM`
  (ignored), `-Bsymbolic` via `-Wl`, `-o`. The `-Wl` / `-Xlinker` options
  are the ld options listed under "ld mode"; a `-Wl` option andoc does not
  know is ignored with the warning "ignoring unsupported linker option" (once
  per run) instead of failing.
* Response files `@file` (whitespace-separated, quotes and backslashes as
  gcc does).
* Input kinds by extension: `.c` / `.i` (compile), `.h` (error:
  "precompiled headers are not supported"), `.o`, `.a`, `.so`, `.so.N`
  (link inputs), `.s` (assemble), `.S`/`.sx` (preprocess and assemble; `-E`
  and the `-M` options work), `.asm` (error), `.cc .cpp .cxx .C .m .mm` (error: "C++/Objective-C is not
  supported by andoc"), unknown extensions are linker inputs.

Compile pipeline per `.c` file: `tokenize_file` -> (prepend `-include`
tokens) -> `preprocess` -> `parse` -> `codegen` into `obj_new(machine,
name)` -> `elf_write_object`. Without `-c`, compile each source to a temp
`.o` (in `$TMPDIR`, default `/tmp`, falling back to the output's
directory if `$TMPDIR` isn't writable — on Android the app sets
`TMPDIR`) and link everything with `link_main`; delete temps afterwards.
Several `.c` files with `-c` and no `-o`: one `.o` each, named after the
source in the current directory. Compile each source in a child process
(`fork`) so global parser state is fresh each time, or reset it — fork is
simpler: `fork` + `waitpid`, run the compile in the child.

Global state set before compiling, in this order: `target` (from
`--target`), `init_types()`, include paths, `init_macros()`, then `-D`/`-U`
in command-line order (`define_macro`/`undef_macro`), then `-include`.

### Include paths

In order: `-I` dirs (`include_paths`), then `-isystem` dirs, then AndoC's
own headers `<resource>/include`, then the sysroot's `usr/local/include`?
(no), `<sysroot>/usr/include/<arch-triple>` (e.g.
`usr/include/aarch64-linux-android`, `usr/include/x86_64-linux-gnu`), then
`<sysroot>/usr/include`, then `-idirafter` dirs. All of the
non-`-I` ones go to `system_include_paths` (they count as system headers
for `-MMD`). `-nostdinc` drops the sysroot and resource dirs.

Resource dir (`andoc_resource_dir`): `$ANDOC_RESOURCE_DIR`, else the
directory of the executable (`/proc/self/exe`, realpath) if it contains
`include/stddef.h`, else its `../lib/andoc`, else the executable's
directory's parent if it contains `include/stddef.h` (running from the
source tree: `./andoc` next to `include/`).

Sysroot: `--sysroot`, else `$ANDOC_SYSROOT`, else
`<resource>/sysroot/<arch>-linux-android` if it exists, else (Linux
target on a Linux host) `/` with the multiarch dir: x86_64 ->
`/usr/include/x86_64-linux-gnu`, aarch64 -> if the host is x86_64, the
cross sysroot `/usr/aarch64-linux-gnu` (headers in
`/usr/aarch64-linux-gnu/include`, libs in `/usr/aarch64-linux-gnu/lib`),
else `/usr/include/aarch64-linux-gnu`. Android on a device: sysroot =
`<resource>/sysroot/<triple>` (Bionic headers and stub libraries copied from
the NDK at app build time), libraries `/system/lib64` as a fallback.

On Linux the directory of the newest installed gcc (`usr/lib/gcc/<triple>/N`,
or `gcc-cross`) is searched last for `-l`: `libgomp.so` and `libquadmath.so`
are only there. Long linker options may have one dash (`-Wl,-strip-all`).

### Link defaults

* `-shared`: inputs + `-L` paths + default lib dirs + `-lc` (Android: also
  `-lm -ldl`; Linux: `-lc` resolves through the libc.so linker script;
  add `libm`). `<resource>/lib/<arch>/libandoc_rt.a` if it exists (the
  runtime support library, not yet written: skip silently if absent), and
  after it the C23 library functions, `libandoc_c23.a` (Android) or
  `libandoc_c23_gnu.a` (Linux), see docs/C23.md.
* executables: Linux: `Scrt1.o crti.o` + inputs + libs + `crtn.o`
  from the sysroot lib dir (`/usr/lib/x86_64-linux-gnu`,
  `/usr/aarch64-linux-gnu/lib`) and `-dynamic-linker` for the arch.
  Android: `<resource>/lib/<arch>/crtbegin_dynamic.o` +
  inputs + libs + `crtend_android.o` (if they exist; else error "cannot link
  executables for Android without crt objects").
* Default lib dirs: Android: `<sysroot>/usr/lib/<arch>-linux-android/<api>`,
  `<sysroot>/usr/lib/<arch>-linux-android`, `/system/lib64` (on device).
  Linux: `/usr/lib/<multiarch>`, `/lib/<multiarch>`, `/usr/lib`, `/lib`
  (or the cross sysroot's `lib`).

## ld mode

`-o`, `-shared`, `-pie`, `-L`, `-l`, `-soname`/`-h`, `-rpath`, `-e`,
`-z defs`/`--no-undefined`, `-z now|relro|noexecstack|...` (ignore the
rest), `-Bsymbolic`, `--exclude-libs LIST` (the archives' symbols are not
exported; andoc's own archives are always treated so), `--as-needed`/`--no-as-needed`, `-E`/`--export-dynamic`,
`-s`, `--version-script=F` / `--version-script F`, `-dynamic-linker F`,
`--build-id*`, `--hash-style=*`, `--eh-frame-hdr`, `-m elf_x86_64 /
aarch64linux` (ignore), `--sysroot=`, `-O1`, `--gc-sections` (ignore),
`--start-group/--end-group` (ignore), `-plugin*` (ignore), `-Bdynamic`,
`-Bstatic` (error if a static-only lib is then required? just ignore),
`--whole-archive` (error: not supported yet).

Also accepted (no effect, a separate value is consumed): `-soname=X` and
`-rpath=X` (the `=` forms, as well as `-soname X`), `-Map FILE` / `-Map=FILE`
(no map file is written), `-rpath-link DIR`,
`-export-dynamic-symbol SYM`, `-Bsymbolic-functions`,
`--enable-new-dtags` / `--disable-new-dtags`, `--no-undefined-version`,
`--undefined-version`, `--hash-style=*`, `--build-id*`, `--warn-*`,
`--no-warn-*`, `--icf=*`, `--sort-section=*`, `--sort-common`,
`--fatal-warnings`, `--copy-dt-needed-entries`, `-EL`/`-EB`, `-O*`.

The ld personality rejects any other option with "unrecognized linker
option"; the cc driver's `-Wl,`/`-Xlinker` path warns once and ignores it.
`-static` with `-shared` is accepted; for an executable it still errors.

## include/ (AndoC's own headers)

Freestanding headers that the compiler provides, written for andoc (they
must also be usable by the NDK's Bionic headers, which `#include_next` some
of them): `stddef.h` (size_t, ptrdiff_t, wchar_t, max_align_t, NULL,
offsetof via `__builtin_offsetof`; honour the `__need_size_t`,
`__need_NULL`, `__need_wchar_t`, `__need_ptrdiff_t`, `__need_wint_t`,
`__need_max_align_t`, `__need_offsetof` protocol used by glibc and Bionic),
`stdarg.h` (va_list = `__builtin_va_list`, `__gnuc_va_list`, va_start /
va_arg / va_end / va_copy via the builtins; `__need___va_list`
protocol), `stdbool.h`, `stdalign.h`, `stdnoreturn.h`, `iso646.h`,
`float.h` (from the `__FLT_*` macros), `limits.h` (define the C limits
from the predefined `__*_MAX__` macros, then `#include_next <limits.h>` if
`__has_include_next(<limits.h>)` so the libc's POSIX limits are added — the
way GCC's limits.h + syslimits.h interplay works on glibc: be careful to not
recurse), `stdint.h` (`#include_next` the libc one if it exists — both
glibc and Bionic have it — else define everything from the predefined
macros), `stdatomic.h` (C11 atomics on top of the `__atomic_*` builtins:
`memory_order`, `atomic_*` typedefs, `atomic_load/store/exchange/
compare_exchange_*/fetch_*`, `_explicit` forms, `atomic_flag`,
`ATOMIC_*_LOCK_FREE`, `atomic_thread_fence`, `atomic_signal_fence`,
`atomic_init`, `kill_dependency`, `ATOMIC_VAR_INIT`), `varargs.h` (error),
`stdckdint.h` (`ckd_add/sub/mul` via the overflow builtins), `unwind.h`
(the functions are in `libandocxx.a`), `cpuid.h` (what the processor has; andoc has no intrinsics for it), `arm_neon.h` /
`immintrin.h` / `emmintrin.h` / `xmmintrin.h` / `x86intrin.h` (an `#error`
"SIMD intrinsics are not supported by andoc" so configure checks fail
cleanly), `float.h`, `tgmath.h` (error: not supported).

## Tests (`tests/driver/run.sh`)

Once the whole compiler links (other agents' modules may not be finished
when you are; write the script anyway and run what you can): flag parsing
(`-dumpmachine`, `-dumpversion`, `-E -DFOO=1`, `-MD -MF`), the `ar`
personality (create, list, extract and compare), and include-path
selection (`-v` output). Additionally write a unit test
`tests/unit/test_driver_args.c` only if you split argument parsing into
testable functions (optional).
