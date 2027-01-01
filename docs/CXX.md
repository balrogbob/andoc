# andoc++: the C++ compiler

andoc++ compiles C++ to the same tree, IR and object files as the C compiler.
It is written from scratch, in C, and brings its own standard library. The aim
is the same as andoc's: fast compiles, efficient code, and building Python
wheels on an Android device.

Status: started 2026-12-24. See "Milestones" for what works.

## What it has to compile

A survey of 40 popular PyPI packages found C++ in 25. Nearly all of those use
templates, exceptions and lambdas; many use `if constexpr` and variadic
templates; few need concepts, and coroutines are rare. The common headers are
`<algorithm> <string> <vector> <memory> <cmath> <atomic> <stdexcept> <limits>
<type_traits> <utility> <functional> <iterator> <map> <unordered_map> <sstream>
<iostream> <mutex> <thread>`. The default is C++17; `-std=c++20` comes later.

## Structure

| File | Contents |
|---|---|
| `src/cxx.h`, `src/cxx_parse.h` | the C++ front end's own structures: scopes, declarations, classes, parser state |
| `src/cxx_names.c` | names, scopes, lookup; `cxx_try` and the saved parser state |
| `src/cxx_parse.c` | declarations: specifiers, declarators, namespaces, class bodies, functions, variables |
| `src/cxx_stmt.c` | function bodies, statements, local variables |
| `src/cxx_expr.c` | expressions, casts, operators |
| `src/cxx_conv.c` | implicit conversions, overload resolution |
| `src/cxx_init.c` | initialization, temporaries, destruction, `new` and `delete` |
| `src/cxx_class.c` | class hierarchy and layout, special member functions, what constructors and destructors do around their bodies |
| `src/cxx_vtable.c` | vtables, thunks, RTTI |
| `src/cxx_except.c` | `throw`, `try`, `noexcept`, lowered to `ND_TRY` |
| `src/cxx_lambda.c` | lambda-expressions: closure classes, captures, conversion to a function pointer |
| `src/cxx_bind.c` | structured bindings |
| `src/cxx_compare.c` | `<=>`, defaulted comparisons, rewritten operator candidates |
| `src/cxx_tls.c` | `thread_local` variables that need code: `_ZTW` and `_ZTH` functions |
| `src/cxx_const.c` | constant evaluation, on the lowered tree |
| `src/cxx_mangle.c` | Itanium C++ ABI names |
| `src/cxx_template.c` | templates: parameters, arguments, specialization, instantiation, class template argument deduction |
| `src/cxx_deduce.c` | function templates: patterns, deduction, partial ordering |
| `src/cxx_concept.c` | concepts, requires-clauses and -expressions, functions with `auto` parameters |
| `include/c++/` | the standard library's headers |
| `runtime/cxx/` | `libandocxx.a`: the C++ ABI functions, the unwinder; `libandocstd*.a`: the library's compiled part |

The C++ parser is separate from `parse.c`. C has its own rules for tags,
compatible types and storage classes, and C compiles must not get slower. The
two share the tokenizer, the preprocessor, `Type`, `Obj`, `Node`, the builtins,
the initializer writer and everything after the tree. `parse.c` exports what
both need through `src/parse.h`.

The C++ front end lowers everything C++ to nodes that C has: a reference is a
pointer, a member function takes `this` as its first parameter, a virtual call
goes through a table. The one exception is exception handling, below.

Two kinds of cleanup exist while a function is parsed: the variables of a scope
(`Cleanup`, undone by `close_scope`) and the temporaries of a full-expression
(`Temp`, undone by `finish_expr`). Both put the destructor calls on the normal
path and, if something in between can throw, an `ND_TRY` around it. The parts of
an object that is not complete yet are cleanups for exceptions alone.

## Names

Symbols follow the Itanium C++ ABI on every target (also on Windows, as mingw
does), so the names are checked against g++ and clang++. The ABI's class layout
and vtables are followed too: objects can be shared with code built by other
compilers where only plain classes are involved.

Attributes that change a name or a symbol: `abi_tag` is part of the mangling,
also where a function's return type or a variable's type brings a tag that its
name does not show. Visibility comes from the declaration, its class, its
namespace or the pragma, and also applies to vtables and typeinfo.

## Constant evaluation

`src/cxx_const.c` interprets the lowered tree, so it follows the same steps as
the program: constructors and destructors are ordinary calls, a virtual call
reads the table's pointer, temporaries are undone by the nodes `finish_expr`
made. Memory is blocks of bytes, with a list of the addresses stored in each and
a map of the bytes that have a value. `new` and `delete` make and free blocks;
one that is left at the end, or is part of the result, is an error. A function
is evaluated only while its body is known. The first reason for giving up is
kept and printed when a constant was required.

It accepts some things that the standard does not: reading a union's member that
was not the last one written, an index past an array inside a larger object, and
reads through a pointer to another type of the same size.

The two branches of `if consteval` are both in the tree: the code generator sees
only the one for run time.

## Class results

A function whose class result is in memory has the address of the result as its first
parameter (`returns_by_address`, `Type.is_sret`). That is every class with a copy
constructor or destructor of its own, and a plain one that the C calling convention
returns in memory. If all `return`s name one variable of the outermost block, it is
made in that place, and nothing is copied (`result_variable`).

## Destructors that throw

They are rare, but the order is defined, so it is followed. If one throws, the
rest of its scope, its temporaries or its array is still destroyed, and a second
exception during that ends in `std::terminate`. g++ differs in two places: it
destroys an initialized variable after the remaining temporaries, and a
function's result after its remaining variables. Here both are destroyed in the
reverse order of construction. `tests/cxx/eh/throwing.py` allows for the first.

## Templates: token replay

A template is kept as its tokens. Instantiating it parses those tokens again
with its parameters bound to types and values, in the scope of the definition.
So there is one parser that works on real types, and no second tree for
dependent code.

- **Function templates:** the parameter types are parsed once with placeholder
  types for the template parameters. Deduction matches these patterns with the
  arguments; then the declaration is replayed with the result.
- **SFINAE:** while a declaration is replayed for overload resolution,
  `error_tok` does not print and exit: it jumps back to the innermost
  `cxx_try()`, and the candidate is dropped. All parser state that a replay
  changes is saved by `cxx_try`.
- **Partial specializations** are placeholder patterns as well; the ordering
  between two of them is deduction of one from the other.
- **Bodies** are replayed only when a function is used, after the declaration
  that uses it, from a work list.
- Names that depend on no parameter are looked up at instantiation too. Code
  that relies on the first of the two lookups is rare.

- **Constraints** are formulas of `&&` and `||` over atoms; an atom is replayed
  under `cxx_try`. Which of two candidates is more constrained is decided on
  their normal forms, whose atoms are compared by token and arguments. A
  function with `auto` parameters is rewritten to a template at token level.
- **Aliases** stay visible in patterns, with what they stand for beside them:
  deduction and mangled names use the latter.

Specializations, builtin traits' operands and concepts are found by a hash of
their arguments. Nesting is limited to 1024 levels, and errors are followed by
an "in instantiation of" trace.

Gaps: template parameters of class type, aggregates in class template argument
deduction and packs of captures with initializers (all C++20), constraints on
the `auto` of a variable or return type (accepted, not checked), and coroutines.
An error in a template that is never instantiated is found only if it stops the
parser from finding the template's end.

## Exceptions

Table-driven ("zero cost"), with the Itanium C++ ABI's tables. Linux and Android
find frames through `.eh_frame`. On both Windows targets they are found through
`.pdata`: a function with a table names `__andoc_seh_handler` as its handler, and
the handler data are a magic number and the address of the table. The handler
itself does nothing, because exceptions are not raised through Windows:
`runtime/cxx/frames_win.h` walks the frames with `RtlVirtualUnwind`. An exception
crosses DLLs that andoc built; it also passes the frames of other compilers, but
their destructors do not run. `catch (...)` does not catch a fault.

### From the front end to the back ends

    ND_TRY       body, handler, eh_ptr, eh_sel, eh_types/eh_ntypes, eh_cleanup
    ND_EH_SEL    the selector value of type `var`, an int
    ND_EH_RESUME continues the search outside the ND_TRY whose handler it is in

An exception that leaves a call in `body` (in `then`) enters `handler` (in
`els`) with the exception object's pointer stored in the local `eh_ptr` and the
selector in the local `eh_sel`, if one of these holds:

- it matches a type of `eh_types`, in order. Each is the `Obj` of a
  `std::type_info`, or NULL for `catch (...)`. `eh_sel` is then the value that
  `ND_EH_SEL` gives for that `Obj`, unique in the function;
- `eh_cleanup` is set and a handler further out catches it. `eh_sel` is then the
  selector of the enclosing `ND_TRY` in the function that matches, or 0.

The body's normal end goes on after the `ND_TRY`. The handler tests `eh_sel`.
`ND_EH_RESUME` jumps to the handler of the next `ND_TRY` outwards with the
pointer and selector copied into its variables, or calls `_Unwind_Resume` when
there is none. A call in a handler belongs to the next `ND_TRY` outwards.
`goto`, `break` and `return` out of a body or handler are plain jumps: the front
end has already put the destructor calls in front of them.

The back ends therefore need no knowledge of C++: the front end lowers `throw`
to `__cxa_throw`, handlers to `__cxa_begin_catch`/`__cxa_end_catch`, `noexcept`
to an `ND_TRY` with a mark, and destructors to cleanups.

A call that cannot throw has `Node.nothrow` set and gets no entry. Inside an
`ND_TRY`, the optimizing back end ends a block at every call that can throw,
with the handler as its second successor (see "Exceptions" in `src/ir.h`).
`mark_nothrow` in `src/ir.c` finds the functions of the file that let no exception
out, and handlers around calls of these go away. As with other compilers, that
does not count what a signal handler throws unless `-fnon-call-exceptions` is given.

What the front end must see to:

- `opt_unwind_tables` is set for a C++ file. Without it there are no tables, and
  an exception that reaches such a function ends in `std::terminate`.
- `eh_ptr` and `eh_sel` are locals of the function.
- A call of the runtime that cannot throw, such as `__cxa_begin_catch` or
  `__cxa_allocate_exception`, is marked `nothrow`. `__cxa_end_catch` can throw:
  it runs the destructor of the exception object.
- `noexcept` is an `ND_TRY` with `eh_terminate`, whose handler calls
  `std::terminate`. The optimizing back end needs no handler for it: the
  personality function calls `std::terminate` itself for a call that the table of
  its function leaves out. So a call there (`IrInst.terminates`) just gets no entry.
- A `goto` into a body or handler from outside is not allowed, as in C++.
- The names of the runtime (`std::exception`, `std::type_info`, `std::bad_cast`,
  `std::terminate`, ...) are outside the inline namespace of the library.

### Tables

- `.eh_frame` (`src/eh_frame.c`) for every function of a C++ file, and for C with
  `-fexceptions`, `-funwind-tables` or `-fasynchronous-unwind-tables`. C has no
  tables otherwise. The rules are exact in the prologue and body, not in
  epilogues, where nothing is thrown. The optimizing back end's helpers for
  complex multiplication never throw and have none.
- `.gcc_except_table` with the personality `__gxx_personality_v0`. Types are
  reached through `DW.ref.*` pointers, so the tables need no dynamic relocations.
- `.cfi_*` in assembly files makes `.eh_frame` as well (`src/asm_cfi.c`), in an
  `asm` of a C file only when C has tables too.
- The linker (`src/link_eh.c`) merges `.eh_frame`: equal CIEs become one, entries
  of discarded functions go away. It writes `.eh_frame_hdr`, a sorted table that
  `PT_GNU_EH_FRAME` points to. It does so only if an input has tables that are
  not those of the C library's or gcc's startup files and libraries, which always
  have some. A program of plain C from andoc is therefore linked as before.

### The runtime

The C files of `runtime/cxx/` hold the ABI, its C++ files the library's compiled
part. `make rt` builds the former into `lib/<arch>/libandocxx.a`, which is the same
for every C library, and the latter with andoc++ into `libandocstd_gnu.a` (glibc);
`tools/android-resources.sh` builds `libandocstd.a` for Android. `__GNUC__` is 11 in C++, as headers of packages expect.
The driver links it after the user's files and before `libandoc_rt.a`, which it
needs for thread-local variables; a program that uses nothing of it gets nothing.

| File | Contents |
| --- | --- |
| `unwind.c`, `unwind_regs.c` | `_Unwind_*`: finds tables with `dl_iterate_phdr` |
| `personality.c` | `__gxx_personality_v0`, the search in `.gcc_except_table` |
| `exception.c` | `__cxa_throw` and its family, `std::terminate`, exception_ptr |
| `typeinfo.c` | the classes of `std::type_info`, catch matching, `__dynamic_cast` |
| `stdexcept.c` | `std::exception` and the exceptions of the language itself |
| `new.c`, `vec.c`, `guard.c` | `operator new`, arrays, static initialization |
| `demangle.c` | `__cxa_demangle` |

- The unwinder is part of it because an Android app cannot count on one. It is
  linked into each shared library with hidden symbols, so every library has its
  own. Type objects are compared by name, so exceptions cross libraries.
- It reads frames of gcc and clang: every CFA rule and expression, signal frames,
  signed return addresses on arm64.
- `struct _Unwind_Context` has the layout of libgcc's, so libstdc++'s personality
  can work with this unwinder and this one with libgcc_s. LLVM's libunwind has
  another layout: on Android, a library with its own libc++ must not be entered
  by an exception of andoc++'s, nor the other way round.
- An exception of another C++ runtime is caught by `catch (...)` only.
- `std::uncaught_exceptions()` counts those of its own library.
- There is no `__register_frame`.
- `__cxa_demangle` writes names as `c++filt --no-verbose` does, and as
  libstdc++'s does. Of 40,974 names from libstdc++'s symbols and g++'s test
  programs, 245 differ: libiberty reads some template parameters that a
  substitution brings into another template in the wrong one of the two, and
  names a closure's constructor after the last name it saw. It bounds the depth
  of a name, the size of its tree and the output, and needs about 300 KB of
  stack at the worst.

### Tests

`tests/cxx/eh/run.sh`. The runtime and the back ends are tested from C with
`-fandoc-eh`, which adds to C the statement

    __andoc_try { ... } __andoc_catch(ptr, sel; type, ...; cleanup) { ... }

with `__andoc_resume;`, `__andoc_sel(type)` and `__andoc_nothrow(call)`. It is for
`runtime/cxx` and the tests, not for programs. `stress.py` writes random programs
in this C and in C++ and compares their output with g++'s. `lambdas.py` does so
with closures and exceptions, `throwing.py` with destructors that throw.

## What every file defines

Inline functions, instances of templates, vtables, `type_info` objects and inline
variables are defined by every file that uses them.

- Each gets a section of its own (`.text.NAME`, `.data.NAME`, ...; `in_group` in
  `src/codegen_common.c`) in a COMDAT group with its name, together with its part
  of `.gcc_except_table`. The linker keeps the first group of a name. Something
  that only `__attribute__((weak))` makes weak is not in a group.
- String literals are in `.rodata.str1.1`, for C too, and the linker keeps one of
  equal ones (`src/link_str.c`).
- Of functions with the same code the linker keeps one (`src/link_icf.c`), as
  what a template makes for one kind of pointer is often what it makes for
  another. `-Wl,--icf=none` keeps all.
- A `type_info` is emitted if a function or an object that is emitted refers to
  it (`emit_on_use`), so not for `if (false) f(typeid(T))`.

pybind11's test module (73 files, x86-64, `-O2`) was 34.9 MB without these, and is 9.2 MB with them; g++ makes 9.7 MB.

## The standard library

Our own, in `include/c++/`, written for short compile times: small headers that
include little, few helper templates, compiler builtins for type traits. It
lives in the inline namespace `std::__ac`, so its symbols never meet those of
libc++ or libstdc++ in the same process. Standard behaviour is the reference,
not another library's internals.

The counts of `shared_ptr` change without locked instructions while the process has
one thread, where the C library tells (`__libc_single_threaded`: glibc 2.32, Android
API 35).

On Windows:

- `x86_64-windows` has 32-bit `long` and 16-bit `wchar_t`. Paths are made of
  `wchar_t`, with drives and servers as root names, and take `char` in the
  system's code page. `std::system_category()` is about the errors of
  `GetLastError`. Files opened without `ios::binary` have `\r\n` at the ends of
  lines, and positions count both. The locks are `SRWLOCK`s (`__ac/threads.h`).
- `x86_64-windows-posix` is as on Linux, except that a path may start with a drive
  (`C:/name`).
- Symbolic links need the developer mode or a privilege.

Each header can be tested without andoc++, with
`clang++ -nostdinc++ -isystem include/c++`.

## Testing

- `tests/cxx/cases/*.cpp`: programs whose output is compared with g++'s, at each
  optimization level and for both architectures.
- `tests/cxx/mangle/`: the symbols of a file compared with g++'s.
- `tests/cxx/errors/`: programs that must be refused.
- `tests/cxx/lib/`: the standard library, built with clang++, g++ and andoc++.
- `tests/cxx/eh/`: exceptions, also through frames built by g++.
- `tests/win/cxx.sh`: the same programs, and those of `tests/win/cxx/`, for both
  Windows targets under Wine.
- C++ packages from PyPI, as with C.

## Milestones

1. **Core** (done): namespaces, references, overloading, classes with
   constructors and destructors, inheritance, virtual functions, operators, new
   and delete, `auto`, `if constexpr`, constexpr functions.
2. **Exceptions** (done): tables, unwinder, ABI runtime, both back ends, both
   linkers, and `throw`, `try`, `noexcept` and destructors in the front end.
3. **Templates** (done): functions, classes, variables, aliases, specializations,
   variadics, SFINAE, deduction guides, and C++20's concepts.
4. **C++11 to 17:** done are lambdas, structured bindings, constant evaluation,
   `thread_local`, attributes, inline assembly, generic lambdas, captured packs,
   bindings of tuple-like classes and class template argument deduction.
5. **Library** (done): the headers above, compiled by andoc++.
6. **Packages:** Cython's C++ mode, then plain extensions (kiwisolver, greenlet,
   ujson), then pybind11 and the packages built on it. Then Andopy's `CXX`.
7. **C++20:** done are `<=>`, designated initializers, `consteval`, `constinit`,
   `using enum`, `char8_t`, concepts; coroutines last.
8. **Windows** (done): exceptions, the runtime and the library for both targets.
