// rotate, reverse, sort, stable_sort and the merges.
#ifndef _AC_SORT_H
#define _AC_SORT_H

#include <__ac/binary_search.h>
#include <__ac/heap.h>
#include <__ac/uninit.h>

__AC_BEGIN

template<class I>
constexpr void reverse(I first, I last) {
  if constexpr (__detail::__is_random<I>) {
    if (first == last)
      return;
    for (--last; first < last; ++first, (void)--last)
      __ac::iter_swap(first, last);
  } else {
    while (first != last && first != --last)
      __ac::iter_swap(first++, last);
  }
}

template<class I>
constexpr I rotate(I first, I middle, I last) {
  if (first == middle)
    return last;
  if (middle == last)
    return first;
  if constexpr (__detail::__is_random<I>) {
    I result = first + (last - middle);
    __ac::reverse(first, middle);
    __ac::reverse(middle, last);
    __ac::reverse(first, last);
    return result;
  } else {
    I next = middle;
    do {
      __ac::iter_swap(first++, next++);
      if (first == middle)
        middle = next;
    } while (next != last);
    I result = first;
    for (next = middle; next != last;) {
      __ac::iter_swap(first++, next++);
      if (first == middle)
        middle = next;
      else if (next == last)
        next = middle;
    }
    return result;
  }
}

namespace __detail {

template<class I, class C>
constexpr void __insertion_sort(I first, I last, C& comp) {
  if (first == last)
    return;
  for (I i = first + 1; i != last; ++i) {
    if (!comp(*i, i[-1]))
      continue;
    __iter_value<I> v = __ac::move(*i);
    I j = i;
    do {
      *j = __ac::move(j[-1]);
      --j;
    } while (j != first && comp(v, j[-1]));
    *j = __ac::move(v);
  }
}

// Sorts three elements in place.
template<class I, class C>
constexpr void __sort3(I a, I b, I c, C& comp) {
  if (comp(*b, *a))
    __ac::iter_swap(a, b);
  if (comp(*c, *b)) {
    __ac::iter_swap(b, c);
    if (comp(*b, *a))
      __ac::iter_swap(a, b);
  }
}

// Splits [first, last), of more than 16 elements, around a median of three.
// Returns p with [first, p) <= [p, last). The two outer samples stop the scans.
template<class I, class C>
constexpr I __split(I first, I last, C& comp) {
  I mid = first + (last - first) / 2;
  __sort3(first + 1, mid, last - 1, comp);
  __ac::iter_swap(first, mid);
  I lo = first + 1, hi = last;
  for (;;) {
    while (comp(*lo, *first))
      ++lo;
    --hi;
    while (comp(*first, *hi))
      --hi;
    if (!(lo < hi))
      return lo;
    __ac::iter_swap(lo, hi);
    ++lo;
  }
}

constexpr int __log2(size_t n) noexcept {
  int l = 0;
  while (n >>= 1)
    l++;
  return l;
}

template<class I, class C>
constexpr void __introsort(I first, I last, int depth, C& comp) {
  while (last - first > 16) {
    if (depth-- == 0) {
      __ac::make_heap(first, last, comp);
      __ac::sort_heap(first, last, comp);
      return;
    }
    I p = __split(first, last, comp);
    // Recurse into the smaller side.
    if (p - first < last - p) {
      __introsort(first, p, depth, comp);
      first = p;
    } else {
      __introsort(p, last, depth, comp);
      last = p;
    }
  }
  __insertion_sort(first, last, comp);
}

// Raw storage for up to the asked number of elements; none if memory is short.
template<class T>
struct __temp_buffer {
  T* data;
  ptrdiff_t capacity;
  explicit __temp_buffer(ptrdiff_t n) noexcept : data(nullptr), capacity(0) {
    if constexpr (alignof(T) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
      if (n > 0)
        data = static_cast<T*>(::operator new(n * sizeof(T), nothrow));
      if (data)
        capacity = n;
    }
  }
  __temp_buffer(const __temp_buffer&) = delete;
  ~__temp_buffer() { ::operator delete(static_cast<void*>(data)); }
};

// Merges the sorted [first, middle) and [middle, last), using the buffer when
// a half fits in it and rotating otherwise.
template<class I, class C, class T>
void __merge_adaptive(I first, I middle, I last, ptrdiff_t n1, ptrdiff_t n2, C& comp,
                      __temp_buffer<T>& buf) {
  if (n1 == 0 || n2 == 0)
    return;
  if (n1 <= buf.capacity || n2 <= buf.capacity) {
    struct Guard {
      T* begin;
      T* end;
      ~Guard() { __ac::destroy(begin, end); }
    } g{buf.data, buf.data};
    if (n1 <= n2) {
      for (I i = first; i != middle; ++i, (void)++g.end)
        ::new (static_cast<void*>(g.end)) T(__ac::move(*i));
      T* a = g.begin;
      I out = first;
      while (a != g.end && middle != last) {
        if (comp(*middle, *a))
          *out = __ac::move(*middle), ++middle;
        else
          *out = __ac::move(*a), ++a;
        ++out;
      }
      __ac::move(a, g.end, out);
    } else {
      for (I i = middle; i != last; ++i, (void)++g.end)
        ::new (static_cast<void*>(g.end)) T(__ac::move(*i));
      T* b = g.end;
      I out = last;
      while (b != g.begin && middle != first) {
        I prev = middle;
        --prev;
        --out;
        if (comp(b[-1], *prev))
          *out = __ac::move(*prev), middle = prev;
        else
          *out = __ac::move(b[-1]), --b;
      }
      __ac::move_backward(g.begin, b, out);
    }
    return;
  }
  if (n1 + n2 == 2) {
    if (comp(*middle, *first))
      __ac::iter_swap(first, middle);
    return;
  }
  I cut1 = first, cut2 = middle;
  ptrdiff_t d1, d2;
  if (n1 > n2) {
    d1 = n1 / 2;
    __ac::advance(cut1, d1);
    cut2 = __ac::lower_bound(middle, last, *cut1, comp);
    d2 = __ac::distance(middle, cut2);
  } else {
    d2 = n2 / 2;
    __ac::advance(cut2, d2);
    cut1 = __ac::upper_bound(first, middle, *cut2, comp);
    d1 = __ac::distance(first, cut1);
  }
  I mid = __ac::rotate(cut1, middle, cut2);
  __merge_adaptive(first, cut1, mid, d1, d2, comp, buf);
  __merge_adaptive(mid, cut2, last, n1 - d1, n2 - d2, comp, buf);
}

template<class I, class C, class T>
void __merge_sort(I first, I last, C& comp, __temp_buffer<T>& buf) {
  ptrdiff_t n = last - first;
  if (n <= 16) {
    __insertion_sort(first, last, comp);
    return;
  }
  I mid = first + n / 2;
  __merge_sort(first, mid, comp, buf);
  __merge_sort(mid, last, comp, buf);
  if (comp(*mid, mid[-1]))
    __merge_adaptive(first, mid, last, n / 2, n - n / 2, comp, buf);
}

}

template<class I, class C>
constexpr void sort(I first, I last, C comp) {
  // On raw pointers, so that a vector's sort and an array's are one function.
  if (first != last)
    __detail::__introsort(__detail::__to_raw(first), __detail::__to_raw(last),
                          2 * __detail::__log2(size_t(last - first)), comp);
}
template<class I>
constexpr void sort(I first, I last) {
  __ac::sort(first, last, less<>());
}

template<class I, class C>
void stable_sort(I first, I last, C comp) {
  ptrdiff_t n = last - first;
  __detail::__temp_buffer<__detail::__iter_value<I>> buf(n > 16 ? (n + 1) / 2 : 0);
  __detail::__merge_sort(__detail::__to_raw(first), __detail::__to_raw(last), comp, buf);
}
template<class I>
void stable_sort(I first, I last) {
  __ac::stable_sort(first, last, less<>());
}

template<class I, class C>
void inplace_merge(I first, I middle, I last, C comp) {
  ptrdiff_t n1 = __ac::distance(first, middle), n2 = __ac::distance(middle, last);
  __detail::__temp_buffer<__detail::__iter_value<I>> buf(n1 < n2 ? n1 : n2);
  __detail::__merge_adaptive(first, middle, last, n1, n2, comp, buf);
}
template<class I>
void inplace_merge(I first, I middle, I last) {
  __ac::inplace_merge(first, middle, last, less<>());
}

__AC_END

#endif
