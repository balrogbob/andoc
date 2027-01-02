// search and the default searcher.
#ifndef _AC_SEARCH_H
#define _AC_SEARCH_H

#include <__ac/algo_base.h>

__AC_BEGIN

template<class I, class P>
constexpr bool all_of(I first, I last, P pred) {
  for (; first != last; ++first)
    if (!pred(*first))
      return false;
  return true;
}
template<class I, class P>
constexpr bool any_of(I first, I last, P pred) {
  for (; first != last; ++first)
    if (pred(*first))
      return true;
  return false;
}
template<class I, class P>
constexpr bool none_of(I first, I last, P pred) { return !__ac::any_of(first, last, pred); }

namespace __detail {
// The first match of [first2, last2) in [first, last), as a pair of its ends.
template<class A, class B, class P>
constexpr pair<A, A> __search(A first, A last, B first2, B last2, P pred) {
  if (first2 == last2)
    return pair<A, A>(first, first);
  for (; first != last; ++first) {
    A i = first;
    B j = first2;
    while (i != last && pred(*i, *j)) {
      ++i;
      if (++j == last2)
        return pair<A, A>(first, i);
    }
    if (i == last)
      break;
  }
  return pair<A, A>(last, last);
}
}

template<class A, class B, class P>
constexpr A search(A first, A last, B first2, B last2, P pred) {
  return __detail::__search(first, last, first2, last2, pred).first;
}
template<class A, class B>
constexpr A search(A first, A last, B first2, B last2) {
  return __ac::search(first, last, first2, last2, equal_to<>());
}

template<class I, class P = equal_to<>>
class default_searcher {
  I __first, __last;
  P __pred;

public:
  constexpr default_searcher(I first, I last, P pred = P())
      : __first(first), __last(last), __pred(pred) {}
  template<class J>
  constexpr pair<J, J> operator()(J first, J last) const {
    return __detail::__search(first, last, __first, __last, __pred);
  }
};

template<class I, class S>
constexpr I search(I first, I last, const S& searcher) {
  return searcher(first, last).first;
}

__AC_END

#endif
