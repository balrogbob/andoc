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
system's, and compares the output. `CXXS`, `OPTS`, `SAN=0` narrow it. Until
the ABI runtime exists the tests link `-lsupc++`.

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

The driver should predefine `PYBIND11_BUILD_ABI` (for example
`"_andocxx"`): pybind11 refuses to compile with a standard library it does not
know.

## What the compiled part expects from the ABI runtime

* `operator new` and `delete` (all forms), `std::nothrow`,
  `std::get_new_handler` and `set_new_handler`.
* The `type_info` class's destructor and the `__cxxabiv1` type_info vtables;
  `__cxa_demangle` and `__cxa_current_exception_type` (`<cxxabi.h>`).
* `std::terminate`, `set_terminate`, `get_terminate`,
  `std::uncaught_exception(s)`.
* `__cxa_current_primary_exception`, `__cxa_rethrow_primary_exception`,
  `__cxa_increment_exception_refcount`,
  `__cxa_decrement_exception_refcount` (`runtime/cxx/abi.h`), for
  `std::exception_ptr`.

The destructors and `what()` of the exception classes are defined weak here.

## Not there, or different

* Headers: `<codecvt>`, `<cuchar>`, `<execution>`, `<memory_resource>`,
  `<scoped_allocator>`, `<strstream>`, `<tgmath>`, and the C++20 ones
  (`<compare>`, `<concepts>`, `<coroutine>`, `<format>`, `<ranges>`, ...)
  except `<bit>`, `<span>` and `<version>`.
* Iterators of `vector`, `string`, `string_view`, `array` and `span` are plain
  pointers, so an unqualified call such as `sort(v.begin(), v.end())` does not
  find `std::sort` as it does with libstdc++.
* `<locale>`: only the "C" locale, with `ctype` and `numpunct`; no money,
  time, message, collate, codecvt, `num_get` or `num_put` facets, and no
  `get_money`, `put_money`, `get_time`.
* Streams: wide file streams convert with the C library; wide streams cannot
  seek to a non-zero offset; `sync_with_stdio(false)` changes nothing.
* `<regex>`: `char` and `wchar_t` with the standard traits' behaviour in the
  "C" locale; a user's traits class is not consulted. Backtracking: a pattern
  that takes too long throws `error_complexity`.
* `<filesystem>`: POSIX paths of `char`; no `u8path`, no wide paths, and
  `directory_entry` caches nothing.
* `unordered_map` and `unordered_set` chain their nodes; they are not flat
  tables. `valarray` has no expression templates.
* `tuple` has no allocator-extended constructors; `shared_ptr` has no atomic
  functions; `promise` and `packaged_task` have no `*_at_thread_exit`;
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
| `<type_traits>` | 7980 | 12870 | 1.6x | 16 / 21 | 8 / 12 |
| `<utility>` | 11560 | 18349 | 1.6x | 19 / 24 | 10 / 15 |
| `<cmath>` | 40350 | 101006 | 2.5x | 39 / 86 | 27 / 67 |
| `<memory>` | 33457 | 110394 | 3.3x | 34 / 94 | 21 / 69 |
| `<functional>` | 30048 | 161689 | 5.4x | 32 / 129 | 20 / 104 |
| `<algorithm>` | 33786 | 71064 | 2.1x | 32 / 57 | 20 / 38 |
| `<string>` | 43092 | 114672 | 2.7x | 48 / 110 | 36 / 91 |
| `<vector>` | 31005 | 90999 | 2.9x | 35 / 78 | 22 / 58 |
| `<optional>` | 17596 | 28022 | 1.6x | 26 / 37 | 14 / 23 |
| `<variant>` | 19855 | 35919 | 1.8x | 28 / 41 | 15 / 27 |
| `<map>` | 36389 | 88923 | 2.4x | 37 / 76 | 24 / 55 |
| `<unordered_map>` | 37616 | 100473 | 2.7x | 37 / 90 | 25 / 70 |
| `<array>` | 20529 | 40366 | 2.0x | 26 / 42 | 14 / 26 |
| `<tuple>` | 16390 | 30314 | 1.8x | 24 / 36 | 13 / 22 |
| `<atomic>` | 12430 | 25680 | 2.1x | 23 / 38 | 12 / 24 |
| `<mutex>` | 31681 | 65176 | 2.1x | 44 / 72 | 28 / 51 |
| `<thread>` | 37778 | 79989 | 2.1x | 42 / 81 | 29 / 55 |
| `<chrono>` | 16626 | 35465 | 2.1x | 30 / 46 | 18 / 31 |
| `<random>` | 80988 | 235904 | 2.9x | 66 / 206 | 54 / 176 |
| `<iostream>` | 70637 | 162220 | 2.3x | 69 / 162 | 54 / 131 |
| `<sstream>` | 72897 | 166481 | 2.3x | 70 / 167 | 56 / 133 |
| `<fstream>` | 73906 | 172352 | 2.3x | 70 / 173 | 56 / 140 |
| `<filesystem>` | 87962 | 240653 | 2.7x | 92 / 274 | 75 / 227 |
| `<regex>` | 70564 | 313206 | 4.4x | 70 / 303 | 54 / 251 |
