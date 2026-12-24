// std::hash and its specializations for the built-in types.
#ifndef _AC_HASH_H
#define _AC_HASH_H

#include <type_traits>

__AC_BEGIN

namespace __detail {
// Hash of a run of bytes (in the compiled part).
size_t __hash_bytes(const void* p, size_t n, size_t seed = 0) noexcept;

// A disabled hash: not constructible, as the standard requires.
struct __no_hash {
  __no_hash() = delete;
  __no_hash(const __no_hash&) = delete;
  __no_hash& operator=(const __no_hash&) = delete;
};
}

template<class T> struct hash;

namespace __detail {
template<class T, bool = is_enum_v<T>> struct __enum_hash : __no_hash {};
template<class T> struct __enum_hash<T, true> {
  size_t operator()(T v) const noexcept {
    return static_cast<size_t>(static_cast<__underlying_type(T)>(v));
  }
};
}
template<class T> struct hash : __detail::__enum_hash<T> {};

// Integers hash to themselves, as in the other implementations.
#define __AC_HASH(T)                                                               \
  template<> struct hash<T> {                                                      \
    using argument_type = T;                                                       \
    using result_type = size_t;                                                    \
    size_t operator()(T v) const noexcept { return static_cast<size_t>(v); }       \
  };
__AC_HASH(bool) __AC_HASH(char) __AC_HASH(signed char) __AC_HASH(unsigned char)
__AC_HASH(wchar_t) __AC_HASH(char16_t) __AC_HASH(char32_t)
__AC_HASH(short) __AC_HASH(unsigned short) __AC_HASH(int) __AC_HASH(unsigned)
__AC_HASH(long) __AC_HASH(unsigned long) __AC_HASH(long long) __AC_HASH(unsigned long long)
#ifdef __cpp_char8_t
__AC_HASH(char8_t)
#endif
#undef __AC_HASH

#define __AC_HASH_FLOAT(T, BYTES)                                                      \
  template<> struct hash<T> {                                                          \
    using argument_type = T;                                                           \
    using result_type = size_t;                                                        \
    size_t operator()(T v) const noexcept {                                            \
      return v != 0 ? __detail::__hash_bytes(&v, BYTES) : 0; /* +0 and -0 agree */     \
    }                                                                                  \
  };
__AC_HASH_FLOAT(float, sizeof(float))
__AC_HASH_FLOAT(double, sizeof(double))
// The x87 format leaves its top bytes undefined.
__AC_HASH_FLOAT(long double, __LDBL_MANT_DIG__ == 64 ? 10 : sizeof(long double))
#undef __AC_HASH_FLOAT

template<class T> struct hash<T*> {
  using argument_type = T*;
  using result_type = size_t;
  size_t operator()(T* p) const noexcept { return reinterpret_cast<size_t>(p); }
};
template<> struct hash<nullptr_t> {
  size_t operator()(nullptr_t) const noexcept { return 0; }
};

__AC_END

#endif
