# Component specs

Each file here specifies one AndoC component: what it must do, its interface
(in `src/andoc.h`), and how it is tested. They are the briefs given to the
agents that write and review each component.

Rules for every component:

* C11, compiled with `cc -std=c11 -Wall -Wno-switch -Isrc`. Must build with
  both gcc and clang, and with the Android NDK's clang (so: no glibc-only
  functions beyond POSIX 2008; no `qsort_r`, no `error.h`, no `obstack`).
* Do not edit `src/andoc.h`, `src/util.c`, `src/obj.c`, `src/target.c` or
  `src/codegen_common.c`. If the interface is missing something, keep a
  private helper in your own file, and write down the change you would like in
  the "Interface requests" section of your final report.
* Only edit the files your spec assigns to you. Other components are being
  written at the same time in the same tree; never run `make` for the whole
  tree, never delete or "fix" files you do not own. Compile your own files
  with `cc -std=c11 -Wall -Wno-switch -Isrc -c src/yourfile.c -o /tmp/...`.
* No new dependencies. No code copied from other compilers (chibicc, tcc,
  lcc, LLVM, GCC); the ideas are fine, the text must be your own.
* Memory: allocate and never free.
* Errors in user code: `error_tok` / `error_at` with a clear message. Internal
  bugs: `unreachable()` or `error("internal error: ...")`.
