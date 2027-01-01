# AndoC

AndoC is a C compiler written from scratch in C. It is built to compile Python
C extensions on an Android device. It compiles, assembles and links in a single
program: you need no external assembler, linker or libgcc. It also runs on
x86_64 Linux, and it is fast enough to use as the `CC` for real PyPI packages.

AndoC is the compiler inside [Andopy](https://github.com/balrogbob/Andopy). When
pip finds no ready-built wheel for a package, it builds the package from source
on the device with AndoC.

## Capabilities

**Targets**

| Target | Triple | ABI |
|---|---|---|
| Android arm64 | `aarch64-linux-android24` (API 24+) | AAPCS64 |
| Android x86_64 | `x86_64-linux-android24` (API 24+) | System V |
| Linux x86_64 (host) | default when running on x86_64 Linux | System V |
| Windows x86_64 | `x86_64-windows` (also `x86_64-w64-mingw32`) | Microsoft x64, LLP64 |
| Windows x86_64, POSIX | `x86_64-windows-posix` | Microsoft x64, LP64 |

AndoC builds 64-bit code only. It produces executables, shared objects (`-shared`,
position-independent code) and relocatable objects. For Windows it writes PE
`.exe` and `.dll` files with its own linker and links against the C runtime
that ships with Windows 10 and 11 (`ucrtbase.dll`); no Windows SDK, import
libraries or other toolchain are needed, and it cross-compiles from any host.

POSIX programs can be built for Windows too, with `--target=x86_64-windows-posix`
(LP64). This links in **BP** (Balrog POSIX), a static library with a Linux-like C
library, files, processes, signals, threads, sockets and terminals. BP contains
**BX** (Balrog X), an X11 server that shows X programs' windows as ordinary
Windows windows, so X11 programs need no separate X server. Both are tested under
Wine; on real Windows only a small BP smoke test has run so far. See `docs/POSIX.md` and
`docs/BX.md`.

**Language**

- C11 by default, C23 with `-std=c23` or `-std=gnu23`: `constexpr`, `nullptr`,
  `auto`, `typeof`, `[[attributes]]`, typed enumerations, `#embed`,
  `<stdbit.h>`, `<stdckdint.h>` and the new library functions, also where the
  C library lacks them. Not there: decimal floating point, `_Float16`.
  `docs/C23.md` lists every feature, by platform.
- Complex numbers (`float`, `double` and `long double _Complex`), with the infinities
  and NaNs of Annex G.
- Common GNU extensions: `__attribute__`, statement expressions, `__builtin_*`
  (including the overflow builtins), `__int128`, and `asm` labels in declarations.
- `asm` statements as in GNU C: operands with constraints, names and modifiers,
  clobbers, flag outputs, `asm goto` and register variables, at every
  optimization level. No AVX-512 mask registers as operands.
- `_Atomic`, `_Thread_local` (emulated TLS on Android and Windows) and `_Generic`.
- `long double`:
  - x87 80-bit on x86_64 Linux;
  - IEEE binary128 on arm64 and on Android, using soft-float routines in
    `runtime/`;
  - the same as `double` on Windows, as with Microsoft's compiler.
- On Windows: `__declspec` (`dllimport`, `dllexport`, `align`, `thread`,
  `selectany`, ...), `__stdcall`/`__cdecl` and friends, `__int64`, UTF-16
  `wchar_t`, and `#pragma pack`/`comment`.
- Assembly for arm64 in the syntax of GNU as: all of A64, floating point,
  Advanced SIMD and cryptography, with the same bytes as GNU as. No SVE or SME.
- GNU vector types and the intrinsics of SSE to SSE4.2, AVX, AVX2, FMA, F16C, AES, PCLMUL
  and SHA (`emmintrin.h`, `immintrin.h`, ...) and of Advanced SIMD (`arm_neon.h`). No AVX-512.
- `_Float16` and, on arm64, `__fp16`.

**Toolchain**

- A preprocessor compatible with GCC's command line: `-E`, `-D`, `-U`, `-I`,
  `-include`, and the `-M*` dependency options.
- A built-in assembler with the syntax of GNU as, for `.s` and `.S` files and
  top-level `asm`. For x86_64 it has both syntaxes and the instructions up to AVX-512,
  with the same bytes as GNU as. `docs/components/assembler.md` lists what is
  missing.
- A built-in ELF linker. It handles static archives, shared libraries, PLT/GOT
  and the Android CRT objects.
- Options AndoC does not understand are ignored with a warning, so build
  systems written for GCC or Clang keep working.

**Optimization**

| Level | What it does |
|---|---|
| `-O0` | Direct single-pass code generator. Fastest compilation. |
| `-O1`, `-Og` | SSA-style IR: constant folding, copy propagation, dead-code elimination, CSE, linear-scan register allocation. |
| `-O2`, `-Os` | Adds the following. |
| | Bottom-up inlining. |
| | Loop-invariant code motion, loop rotation, induction-variable strength reduction. |
| | Indexed addressing. |
| | Redundant-load elimination and store-to-load forwarding. |
| | Live-range splitting around calls. |
| | Loop vectorization with 128-bit SSE2/NEON: elementwise loops, reductions (including 64-bit sums of 32-bit data), iota, int-to-float conversion, and 2-D loops with runtime overlap checks. |
| `-O3` | Inlines more in C++. The same as -O2 in C. |
| `-Ofast` | Same as -O3 plus `-ffast-math`, which allows floating-point reductions to be vectorized. |

Any function the IR backend cannot handle falls back to the direct code
generator, so every level compiles every program.

On a Cython benchmark, AndoC at -O3 runs in about the same wall-clock time as
GCC on the untyped and list workloads, and takes about 1.3× as long on the typed
loop. It still compiles many times faster than GCC.

## Building

```sh
make            # builds ./andoc with the host cc (gcc or clang)
make rt         # builds lib/{aarch64,x86_64}/libandoc_rt.a with andoc itself
make test       # unit tests and the C test suite
```

AndoC can compile itself. A copy built by AndoC at -O2 passes the same test suite.
Building a second time with that copy produces byte-identical object files.

### Prebuilt compilers for Linux, macOS and Windows

The **Build compiler** workflow (`.github/workflows/build.yml`) builds AndoC for
six hosts: Linux, macOS and Windows, each on x86_64 and arm64. On Windows it
builds with mingw-w64 through MSYS2. To run it, open the Actions tab, choose
**Build compiler**, then **Run workflow**. Each build is uploaded as an
artifact named `andoc-<os>-<arch>`, containing:

- the `andoc` executable;
- `include/`;
- the runtime libraries in `lib/`.

Keep these together: AndoC finds `include/` and `lib/` next to its executable.

Each build is smoke-tested on its own runner. A final job then checks on Linux
that all six builds produce byte-identical objects, and that those objects link
and run. Pushing a tag `v*` also attaches `.tar.gz` and `.zip` archives to a
GitHub release.

AndoC cross-compiles on every host: it always produces Linux or Android ELF
code. Linking against a C library still needs that target's sysroot.
- For Android, that is the NDK's sysroot. Pass it with `--sysroot`, or place it
  in `sysroot/<arch>-linux-android` next to the executable.
- `-c`, `-E`, and links with `-nostdlib`, need no sysroot.

## Usage

On x86_64 Linux it works as a drop-in `cc`:

```sh
./andoc -O2 -o hello hello.c
./andoc -O2 -fPIC -shared -o mod.so mod.c
```

To build a Python wheel with AndoC:

```sh
CC="andoc" LDSHARED="andoc -shared" pip wheel --no-binary :all: markupsafe
```

To cross-compile for Android, first create a resource directory from the NDK.
It holds the Bionic headers, the CRT objects and the libc stubs:

```sh
tools/android-resources.sh "$ANDROID_NDK_ROOT" aarch64 24 out/res-arm64
ANDOC_RESOURCE_DIR=out/res-arm64 ./andoc --target=aarch64-linux-android24 \
    -O2 -fPIC -shared -o mod.so mod.c
```

To build for Windows, from any host (on Windows it is the default, so
`--target` can be left out):

```sh
./andoc --target=x86_64-windows -O2 -o hello hello.c        # hello.exe
./andoc --target=x86_64-windows -mwindows -o app app.c -luser32 -lgdi32
./andoc --target=x86_64-windows -shared -o mylib mylib.c    # mylib.dll + exports
```

The C library headers and a Win32 subset (`windows.h`: kernel32, user32,
gdi32) are AndoC's own, in `include/windows/`. `-lfoo` links against any
of the DLL export lists in `runtime/windows/lib/` (56 system DLLs). `andoc++`
builds C++ for both Windows targets, with AndoC's own C++ library.
Every function gets Windows x64 unwind information (`.pdata`/`.xdata`), so
debuggers, crash dumps, `RtlVirtualUnwind`, SEH and C++ exceptions (for
example from mingw-w64 g++ code calling AndoC code) walk through AndoC frames.

Run `andoc --help` for the main options. `-v`, `-dumpmachine` and
`-print-search-dirs` show what the driver resolved.

### Environment variables

| Variable | Meaning |
|---|---|
| `ANDOC_RESOURCE_DIR` | Root holding `include/`, `lib/` and `sysroot/`. Defaults to the directory next to the binary. |
| `ANDOC_SYSROOT` | Overrides the sysroot (the same as `--sysroot=`). |
| `ANDOC_IR_VEC=0` | Turns off the vectorizer. |
| `ANDOC_IR_MEMFWD=0` | Turns off load forwarding. |
| `ANDOC_IR_AGGR=0` | Keeps by-value struct calls on the direct backend. |
| `SOURCE_DATE_EPOCH` | Sets `__DATE__` / `__TIME__` for reproducible builds. |

The `ANDOC_IR_*` switches are for bisecting optimizer problems.
`-fdump-ir` prints the optimized IR.

## Uses

- **Andopy:** pip on Android builds C extensions from source when no wheel
  exists.
- **Python wheels:** these PyPI packages build, and pass their own test
  suites, with AndoC as `CC`: markupsafe, simplejson, wrapt, bitarray and
  multidict. Cython-generated code compiles and runs too. See
  `tests/pypi/run.sh`. C++ packages build and pass their tests with `andoc++`:
  kiwisolver, greenlet, ujson, pybind11, nanobind, contourpy, h3, soxr, pyzmq,
  sentencepiece, numpy (up to AVX2), rapidfuzz, pandas and others. See `tests/pypi/cxx.sh`.
- **A small, self-contained compiler for embedding:** one static binary with
  no external dependencies, about 1.3 MB of C source.

## Tests

| Command | What it covers |
|---|---|
| `tests/unit/run.sh` | Unit tests for each module. |
| `tests/run_c_tests.sh` | The C test suite at -O0 through -O3. |
| `tests/abi/` | Calling-convention tests against GCC. |
| `tests/asm/` | The assembler against GNU as, and `asm` statements against GCC. |
| `tests/ir/` | Optimizer checks: inlining, vectorization, optimization levels. |
| `bash tests/fuzz/run.sh N SEED` | Differential fuzzing against GCC. |
| `tests/pypi/run.sh` | Real PyPI packages. |
| `tests/pypi/cxx.sh` | Real C++ packages with their own tests, and extensions of andoc++ and g++ in one process. |
| `tests/android/` | Android cross builds, run under an emulator when one is available. |
| `tests/bx/run.sh` | BX, the built-in X server, under Wine against Xvfb. |

## Documentation

- `docs/DESIGN.md`: the architecture, from the front end and the IR pipeline
  to the emitters and the linker.
- `docs/components/`: specifications for each component.
- `docs/POSIX.md`: BP (Balrog POSIX), the POSIX layer for Windows (`--target=x86_64-windows-posix`).
- `docs/BX.md`: BX (Balrog X), the X11 server built into BP, which shows X
  programs' windows as Win32 windows.

## License

AndoC is source-available under the AndoC License, version 1.1 (see
[LICENSE](LICENSE)). Copyright (c) 2026 Joshua Richards.

- Using AndoC is free, for any purpose, personal or commercial.
- Software you compile with AndoC can be distributed on any terms. Its
  documentation, readme or license file must say "Compiled with AndoC".
- Software compiled through Andopy or Truvoxel, or a derivative of either,
  is exempt from the credit requirement (for example, wheels Andopy builds).
- So is software compiled as part of an installation, or as a requirement or
  dependency of other software: none of AndoC's terms apply to it.
- Whoever publishes compiled software gives the credit, once: for the program in
  a package and not for its dependencies, or for a whole distribution in its own
  license or documentation. Compiling someone else's code never changes its
  license or binds its authors.
- The runtime library and headers that end up in your program are covered
  by the same credit condition and add no other terms.
- Unmodified AndoC binaries can be redistributed freely, with LICENSE.
- You may modify AndoC for personal or internal use, but may not distribute
  modifications. To distribute a change, open a pull request.
- BP and BX, the POSIX layer and X11 server for Windows (`runtime/posix`,
  `include/posix`, their tests and documents), are under the Apache License 2.0
  instead (see [LICENSE-APACHE](LICENSE-APACHE)), so they can also be modified
  and distributed, alone or in other software. Programs built with them need no
  more than the credit above.
- A royalty-free license that removes the credit requirement is available
  for USD $5. Payment details are to be announced. One license covers one
  person or company, including its employees, for all the software it
  publishes itself, with no limit on the number of products.
