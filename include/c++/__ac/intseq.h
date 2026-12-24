// integer_sequence
#ifndef _AC_INTSEQ_H
#define _AC_INTSEQ_H

#include <__ac/config.h>

__AC_BEGIN

template<class T, T... I>
struct integer_sequence {
  using value_type = T;
  static constexpr size_t size() noexcept { return sizeof...(I); }
};
#if __has_builtin(__make_integer_seq)
template<class T, T N> using make_integer_sequence = __make_integer_seq<integer_sequence, T, N>;
#else
template<class T, T N> using make_integer_sequence = integer_sequence<T, __integer_pack(N)...>;
#endif
template<size_t... I> using index_sequence = integer_sequence<size_t, I...>;
template<size_t N> using make_index_sequence = make_integer_sequence<size_t, N>;
template<class... T> using index_sequence_for = make_index_sequence<sizeof...(T)>;

__AC_END

#endif
