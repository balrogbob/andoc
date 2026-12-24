// The function objects for the operators.
#ifndef _AC_OPERATORS_H
#define _AC_OPERATORS_H

#include <__ac/move.h>

__AC_BEGIN

#define __AC_BINARY(name, op, result)                                                 \
  template<class T = void> struct name {                                              \
    using first_argument_type = T;                                                    \
    using second_argument_type = T;                                                   \
    using result_type = result;                                                       \
    constexpr result_type operator()(const T& a, const T& b) const { return a op b; } \
  };                                                                                  \
  template<> struct name<void> {                                                      \
    using is_transparent = void;                                                      \
    template<class A, class B>                                                        \
    constexpr auto operator()(A&& a, B&& b) const                                     \
        noexcept(noexcept(static_cast<A&&>(a) op static_cast<B&&>(b)))                \
        -> decltype(static_cast<A&&>(a) op static_cast<B&&>(b)) {                     \
      return static_cast<A&&>(a) op static_cast<B&&>(b);                              \
    }                                                                                 \
  };
__AC_BINARY(plus, +, T)
__AC_BINARY(minus, -, T)
__AC_BINARY(multiplies, *, T)
__AC_BINARY(divides, /, T)
__AC_BINARY(modulus, %, T)
__AC_BINARY(equal_to, ==, bool)
__AC_BINARY(not_equal_to, !=, bool)
__AC_BINARY(greater, >, bool)
__AC_BINARY(less, <, bool)
__AC_BINARY(greater_equal, >=, bool)
__AC_BINARY(less_equal, <=, bool)
__AC_BINARY(logical_and, &&, bool)
__AC_BINARY(logical_or, ||, bool)
__AC_BINARY(bit_and, &, T)
__AC_BINARY(bit_or, |, T)
__AC_BINARY(bit_xor, ^, T)
#undef __AC_BINARY

#define __AC_UNARY(name, op, result)                                       \
  template<class T = void> struct name {                                   \
    using argument_type = T;                                               \
    using result_type = result;                                            \
    constexpr result_type operator()(const T& a) const { return op a; }    \
  };                                                                       \
  template<> struct name<void> {                                           \
    using is_transparent = void;                                           \
    template<class A>                                                      \
    constexpr auto operator()(A&& a) const                                 \
        noexcept(noexcept(op static_cast<A&&>(a)))                         \
        -> decltype(op static_cast<A&&>(a)) {                              \
      return op static_cast<A&&>(a);                                       \
    }                                                                      \
  };
__AC_UNARY(negate, -, T)
__AC_UNARY(logical_not, !, bool)
__AC_UNARY(bit_not, ~, T)
#undef __AC_UNARY

__AC_END

#endif
