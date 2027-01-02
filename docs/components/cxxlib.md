# Component: C++ standard library

Files: `include/c++/` (headers; shared pieces in `include/c++/__ac/`),
`runtime/cxx/*.cpp` (the compiled part, apart from the ABI runtime, which is
C), `tests/cxx/lib/`.

Written from the standard's specification; no code of another library.
Everything is in `std::__ac` (inline), except what the C++ ABI fixes the
names of.

## Testing

`tests/cxx/lib/run.sh` builds each test with clang++ and g++, at -O0, -O2 and
with the sanitizers where installed, against this library and against the
system's, and compares the output. `CXXS`, `OPTS`, `SAN=0` narrow it; `CXXS=$PWD/andoc` tests
andoc++ itself. A test with `// needs: concepts` is skipped for a compiler without them. They
link the runtime `libandocxx.a` (`make rt`, which needs `./andoc`) and nothing else but
the C library; only the sanitizers' builds add the sanitizers' runtimes.

## Building the compiled part

`runtime/cxx/build_lib.sh` compiles the files of `runtime/cxx/*.cpp` with
andoc++, as C++17. The objects depend on the C library's headers, so there is
one archive for each C library: `make rt` makes `lib/ARCH/libandocstd_gnu.a`
for the architectures whose glibc headers the machine has, and
`tools/android-resources.sh` makes `libandocstd.a` from the NDK's headers.

## What andoc++ must provide

Language: C++17 (inline and nested namespaces, variadic templates, fold
expressions, `if constexpr`, inline variables, variable templates and their
partial specializations, deduction guides, structured bindings, SFINAE with
`enable_if` and `void_t`, a little expression SFINAE, `decltype(auto)`,
user-defined literals, `alignas`, `thread_local`). The headers also compile
as C++20 (`consteval` is not used).

Extensions: `__attribute__((weak))`, `__attribute__((init_priority(101)))`
(the standard streams), `__asm__("name")` on a variable (the same file),
`#include_next`, `__has_builtin`, `__int128`, `[[no_unique_address]]`
in C++17.

Type traits: `__is_same`, `__is_base_of`, `__is_convertible`,
`__is_constructible`, `__is_nothrow_constructible`,
`__is_trivially_constructible`, `__is_assignable`, `__is_nothrow_assignable`,
`__is_trivially_assignable`, `__is_destructible`, `__is_nothrow_destructible`,
`__is_trivially_destructible`, `__is_trivially_copyable`, `__is_trivial`,
`__is_standard_layout`, `__is_pod`, `__is_empty`, `__is_polymorphic`,
`__is_abstract`, `__is_aggregate`, `__is_final`, `__is_class`, `__is_union`,
`__is_enum`, `__underlying_type`, `__has_virtual_destructor`,
`__has_unique_object_representations`. The three `destructible` traits fall
back on library code where `__has_builtin` says they are missing.

Optional (used when `__has_builtin` finds them): `__type_pack_element`,
`__make_integer_seq` (else `__integer_pack`, so one of the two is needed),
`__builtin_bit_cast` (needed for C++20 `std::bit_cast`).

Functions: `__builtin_addressof`, `__builtin_launder`,
`__builtin_is_constant_evaluated`, `__builtin_abort`, `__builtin_memcpy`,
`__builtin_memmove`, `__builtin_memset`, `__builtin_memcmp`,
`__builtin_memchr`, `__builtin_strlen`, `__builtin_strcmp`,
`__builtin_clzll`, `__builtin_ctzll`, `__builtin_popcountl`,
`__builtin_popcountll`, `__builtin_add_overflow`, `__builtin_mul_overflow`,
`__builtin_huge_val`, `__builtin_nan`, `__builtin_nans`, `__builtin_fabs[fl]`,
`__builtin_labs`, `__builtin_llabs`, `__builtin_fpclassify`,
`__builtin_isfinite`, `__builtin_isinf`, `__builtin_isnan`,
`__builtin_isnormal`, `__builtin_signbit`. The ones on memory, strings, bits,
`addressof` and `launder` must be usable in constant expressions where the
function using them is `constexpr`.

Atomics: `__atomic_load[_n]`, `__atomic_store[_n]`, `__atomic_exchange`,
`__atomic_compare_exchange[_n]`, `__atomic_fetch_{add,sub,and,or,xor}`,
`__atomic_{add,sub}_fetch`, `__atomic_test_and_set`, `__atomic_clear`,
`__atomic_thread_fence`, `__atomic_signal_fence`,
`__atomic_always_lock_free`, `__atomic_is_lock_free`. Objects whose size is
not 1, 2, 4 or 8 need libatomic's functions.

Predefined macros: `__SIZE_TYPE__`, `__PTRDIFF_TYPE__`, `__WINT_TYPE__`,
`__UINT_LEAST16_TYPE__`, `__UINT_LEAST32_TYPE__`, `__INT_MAX__`,
`__FLT_MAX__`, `__DBL_MAX__`, `__LDBL_MAX__`, `__LDBL_MANT_DIG__`,
`__BYTE_ORDER__`, `__SIZEOF_INT128__`, `__STDCPP_DEFAULT_NEW_ALIGNMENT__`,
`__cpp_exceptions`, `__cpp_rtti`, `__cpp_aligned_new`, `__cpp_char8_t`.

The driver predefines `PYBIND11_BUILD_ABI` as `"_andocxx"` and, for nanobind,
`_LIBCPP_ABI_VERSION` as `_andocxx`: pybind11 and nanobind refuse to
compile with a standard library it does not know.

`bits/floatn.h` and `bits/math-vector.h` stand before glibc's files of the same
name, which use `__float128` modes and vector types when `__GNUC__` is 11.

## What comes from the ABI runtime

The C files of `runtime/cxx/` ([CXX.md](../CXX.md), "Exceptions") provide
`operator new` and `delete`, the new handler, `std::terminate` and its handler,
the `type_info` classes, the `__cxa_*` functions (exception_ptr's among them),
`__cxa_demangle`, and the only definitions of the destructors and `what()` of
`std::exception` and the classes of `<new>`, `<typeinfo>` and `<stdexcept>`.

g++ without `-mpopcnt` turns `__builtin_popcount` in a user's program into a
call into libgcc; the headers count bits themselves there.

## Not there, or different

* Headers: `<codecvt>`, `<cuchar>`, `<execution>`, `<scoped_allocator>`,
  `<strstream>`, `<tgmath>`, and of C++20 `<coroutine>` and
  `<syncstream>`.
* `to_chars` for floating point is our own (`runtime/cxx/decimal.h`): Schubfach
  for the shortest digits of `float` and `double`, exact digits for a given
  precision. `from_chars` uses the C library's `strtod`.
* `<format>` is compiled code in the library (`runtime/cxx/format.cpp`): a call
  makes an array of arguments, and the check of its format string works on an
  array of their kinds. There are no formatters for `<chrono>`, for ranges and
  tuples (C++23), nor the `?` type. Marks that combine with a character are
  recognized by a few ranges, not by Unicode's grapheme rules.
* `<ranges>` has the C++20 views and adaptors except `lazy_split`. The
  algorithms of `std::ranges` check the kinds of their iterators and ranges, but
  not that a projection or predicate fits them: that is an error inside the
  algorithm.
* Waiting for an atomic, which `<semaphore>`, `<latch>` and `<barrier>` do too,
  uses a table of 16 mutexes and condition variables in the library; there is
  no futex. `make_shared` takes no arrays of more than one dimension.
* Iterators of `vector` and `string` are a class over a pointer
  (`__ac/wrap_iter.h`); those of `string_view`, `array`, `span` and
  `initializer_list` are plain pointers, so an unqualified call such as
  `sort(a.begin(), a.end())` on an `array` does not find `std::sort`.
* `<locale>`: only the "C" locale, with `ctype`, `numpunct`, `collate` and
  `messages` (no catalogs); no money, time, codecvt, `num_get` or `num_put`
  facets, and no `get_money`, `put_money`, `get_time`.
* Streams: wide file streams convert with the C library; wide streams cannot
  seek to a non-zero offset; `sync_with_stdio(false)` changes nothing.
* `<regex>`: `char` and `wchar_t` with the standard traits' behaviour in the
  "C" locale; a user's traits class is not consulted. Backtracking: a pattern
  that takes too long throws `error_complexity`.
* `<filesystem>`: POSIX paths of `char`; no `u8path`, no wide paths, and
  `directory_entry` caches nothing.
* `unordered_map` and `unordered_set` chain their nodes; they are not flat
  tables. `valarray` has no expression templates.
* `tuple` has no allocator-extended constructors; there is no
  `atomic<shared_ptr>`; `promise` and `packaged_task` have no `*_at_thread_exit`;
  `<chrono>` has no calendar or time zones; `<random>`'s stream operators
  cover the engines `linear_congruential` and `mersenne_twister` only, and the
  distributions give other sequences than libstdc++'s (the standard fixes
  only the engines).
* `string` assumes a little-endian target.
* The C headers wrap the C library's. andoc's own `include/stddef.h` defines
  `NULL` as `((void*)0)` also for C++; andoc's C headers need C++ handling.

## Header cost

One include per file, clang 18, `-std=c++17`, against libstdc++ 13. Times are
the best of five `-fsyntax-only` runs in milliseconds, ours / libstdc++.

| Header | Tokens | libstdc++ | Ratio | clang++ | g++ |
|---|---|---|---|---|---|
| `<type_traits>` | 7980 | 12870 | 1.6x | 28 / 32 | 15 / 21 |
| `<utility>` | 11560 | 18349 | 1.6x | 33 / 43 | 21 / 30 |
| `<cmath>` | 40350 | 101006 | 2.5x | 68 / 155 | 53 / 122 |
| `<memory>` | 34372 | 110394 | 3.2x | 62 / 215 | 47 / 104 |
| `<functional>` | 30952 | 161689 | 5.2x | 53 / 224 | 35 / 172 |
| `<algorithm>` | 34721 | 71064 | 2.0x | 48 / 90 | 36 / 63 |
| `<string>` | 44067 | 114672 | 2.6x | 77 / 165 | 56 / 134 |
| `<vector>` | 31980 | 90999 | 2.8x | 53 / 128 | 33 / 85 |
| `<optional>` | 17596 | 28022 | 1.6x | 36 / 50 | 22 / 41 |
| `<variant>` | 19855 | 35919 | 1.8x | 41 / 60 | 24 / 39 |
| `<map>` | 37304 | 88923 | 2.4x | 70 / 148 | 49 / 84 |
| `<unordered_map>` | 38531 | 100473 | 2.6x | 69 / 173 | 43 / 126 |
| `<array>` | 21433 | 40366 | 1.9x | 43 / 71 | 28 / 45 |
| `<tuple>` | 16390 | 30314 | 1.8x | 38 / 60 | 24 / 44 |
| `<atomic>` | 12430 | 25680 | 2.1x | 44 / 59 | 25 / 49 |
| `<mutex>` | 31681 | 65176 | 2.1x | 66 / 119 | 42 / 111 |
| `<thread>` | 37778 | 79989 | 2.1x | 80 / 151 | 62 / 110 |
| `<chrono>` | 16626 | 35465 | 2.1x | 43 / 70 | 28 / 49 |
| `<random>` | 81963 | 235904 | 2.9x | 110 / 376 | 85 / 265 |
| `<iostream>` | 71612 | 162220 | 2.3x | 120 / 281 | 108 / 219 |
| `<sstream>` | 73872 | 166481 | 2.3x | 100 / 243 | 106 / 213 |
| `<fstream>` | 74881 | 172352 | 2.3x | 130 / 279 | 97 / 226 |
| `<filesystem>` | 88937 | 240653 | 2.7x | 142 / 430 | 122 / 352 |
| `<regex>` | 71610 | 313206 | 4.4x | 96 / 514 | 81 / 442 |

## Run time

g++ 13 `-O2` on x86_64, best of runs, milliseconds, ours / libstdc++.

| Work | Ours | libstdc++ | Ratio |
|---|---|---|---|
| `vector` push_back | 13 | 18 | 0.74 |
| `std::sort` of a `vector` | 79 | 79 | 1.00 |
| iterating a `vector` | 34 | 37 | 0.92 |
| `string` append | 6 | 11 | 0.51 |
| `string::find` | 31 | 29 | 1.06 |
| `map` insert and find | 160 | 197 | 0.81 |
| `unordered_map<unsigned>` insert and find | 73 | 102 | 0.71 |
| `unordered_map<string>` with `to_string` | 49 | 36 | 1.36 |
| `ostringstream << int` | 20 | 18 | 1.13 |
| `ostringstream << double` | 23 | 26 | 0.88 |
| call through `std::function` | 52 | 54 | 0.97 |
| `shared_ptr` assignment, same owner | 1.2 | 1.2 | 0.98 |

`shared_ptr` counts are always atomic; libstdc++ on glibc skips that while the
process has one thread.
