// The views and the adaptors of std::views.
#ifndef _AC_VIEWS_H
#define _AC_VIEWS_H

#include <__ac/range_access.h>
#include <iosfwd>
#include <optional>
#include <span>
#include <string_view>
#include <tuple>

__AC_BEGIN

namespace ranges {
namespace __detail {
template<class R> concept __simple_view = view<R> && range<const R> &&
  same_as<iterator_t<R>, iterator_t<const R>> && same_as<sentinel_t<R>, sentinel_t<const R>>;
template<bool Const, class T> using __maybe_const = conditional_t<Const, const T, T>;
template<class I> concept __arrow =
  input_iterator<I> && (is_pointer_v<I> || requires(const I& i) { i.operator->(); });
template<class T, class U> concept __unlike = !same_as<remove_cvref_t<T>, U>;

// An object that assignment can replace although T has none, as lambdas.
template<class T>
struct __box {
  optional<T> __v;
  constexpr __box() requires default_initializable<T> : __v(in_place) {}
  constexpr __box() requires (!default_initializable<T>) = default;
  constexpr explicit __box(T v) : __v(in_place, __ac::move(v)) {}
  __box(const __box&) = default;
  __box(__box&&) = default;
  constexpr __box& operator=(const __box& o) {
    if (this != __builtin_addressof(o)) {
      __v.reset();
      if (o.__v)
        __v.emplace(*o.__v);
    }
    return *this;
  }
  constexpr __box& operator=(__box&& o) {
    if (this != __builtin_addressof(o)) {
      __v.reset();
      if (o.__v)
        __v.emplace(__ac::move(*o.__v));
    }
    return *this;
  }
  constexpr T& operator*() noexcept { return *__v; }
  constexpr const T& operator*() const noexcept { return *__v; }
};
template<class T> requires copyable<T> && default_initializable<T>
struct __box<T> {
  [[no_unique_address]] T __v = T();
  constexpr __box() = default;
  constexpr explicit __box(T v) : __v(__ac::move(v)) {}
  constexpr T& operator*() noexcept { return __v; }
  constexpr const T& operator*() const noexcept { return __v; }
};
// The begin() that a view has to find once, as its range is no random access one.
template<class I>
struct __cache {
  optional<I> __i;
  constexpr __cache() = default;
  constexpr __cache(const __cache&) noexcept {}
  constexpr __cache(__cache&& o) noexcept { o.__i.reset(); }
  constexpr __cache& operator=(const __cache& o) noexcept {
    if (this != __builtin_addressof(o))
      __i.reset();
    return *this;
  }
  constexpr __cache& operator=(__cache&& o) noexcept {
    __i.reset();
    o.__i.reset();
    return *this;
  }
};
template<class I, class Max> struct __capped_category {
  using type = conditional_t<derived_from<__iter_cat<I>, Max>, Max, __iter_cat<I>>;
};
// iterator_category, which is there only for what C++17 calls a forward iterator.
template<class I, class Max, bool = forward_iterator<I>> struct __category {};
template<class I, class Max> struct __category<I, Max, true> {
  using iterator_category = typename __capped_category<I, Max>::type;
};
}

// view | closure, and closure | closure
template<class D> struct range_adaptor_closure {};
namespace __detail {
template<class D> void __closure_of(const range_adaptor_closure<D>&);
template<class T> concept __closure = requires(const remove_cvref_t<T>& t) { __detail::__closure_of(t); };
template<class F, class G>
struct __pipe : range_adaptor_closure<__pipe<F, G>> {
  [[no_unique_address]] F f;
  [[no_unique_address]] G g;
  constexpr __pipe(F a, G b) : f(__ac::move(a)), g(__ac::move(b)) {}
  template<class R> requires invocable<const F&, R> && invocable<const G&, invoke_result_t<const F&, R>>
  constexpr auto operator()(R&& r) const& { return g(f(__ac::forward<R>(r))); }
  template<class R> requires invocable<F, R> && invocable<G, invoke_result_t<F, R>>
  constexpr auto operator()(R&& r) && { return __ac::move(g)(__ac::move(f)(__ac::forward<R>(r))); }
};
template<class A, class B>
struct __bound : range_adaptor_closure<__bound<A, B>> {
  [[no_unique_address]] B arg;
  constexpr explicit __bound(B b) : arg(__ac::move(b)) {}
  template<class R> requires invocable<const A&, R, const B&>
  constexpr auto operator()(R&& r) const& { return A()(__ac::forward<R>(r), arg); }
  template<class R> requires invocable<const A&, R, B>
  constexpr auto operator()(R&& r) && { return A()(__ac::forward<R>(r), __ac::move(arg)); }
};
// An adaptor with one argument after the range: f(r, x) and f(x)(r).
template<class A>
struct __adaptor {
  template<class X> constexpr auto operator()(X&& x) const {
    return __bound<A, decay_t<X>>(__ac::forward<X>(x));
  }
};
}
template<class R, class F>
  requires __detail::__closure<F> && range<R> && invocable<F, R>
constexpr auto operator|(R&& r, F&& f) { return __ac::forward<F>(f)(__ac::forward<R>(r)); }
template<class F, class G> requires __detail::__closure<F> && __detail::__closure<G>
constexpr auto operator|(F&& f, G&& g) {
  return __detail::__pipe<decay_t<F>, decay_t<G>>(__ac::forward<F>(f), __ac::forward<G>(g));
}

// empty_view and single_view
template<class T> requires is_object_v<T>
class empty_view : public view_interface<empty_view<T>> {
public:
  static constexpr T* begin() noexcept { return nullptr; }
  static constexpr T* end() noexcept { return nullptr; }
  static constexpr T* data() noexcept { return nullptr; }
  static constexpr size_t size() noexcept { return 0; }
  static constexpr bool empty() noexcept { return true; }
};
template<class T> inline constexpr bool enable_borrowed_range<empty_view<T>> = true;
template<copy_constructible T> requires is_object_v<T>
class single_view : public view_interface<single_view<T>> {
  __detail::__box<T> __v;

public:
  constexpr single_view() requires default_initializable<T> = default;
  constexpr explicit single_view(const T& v) : __v(v) {}
  constexpr explicit single_view(T&& v) : __v(__ac::move(v)) {}
  template<class... A> requires constructible_from<T, A...>
  constexpr explicit single_view(in_place_t, A&&... a) : __v(T(__ac::forward<A>(a)...)) {}
  constexpr T* begin() noexcept { return data(); }
  constexpr const T* begin() const noexcept { return data(); }
  constexpr T* end() noexcept { return data() + 1; }
  constexpr const T* end() const noexcept { return data() + 1; }
  static constexpr size_t size() noexcept { return 1; }
  static constexpr bool empty() noexcept { return false; }
  constexpr T* data() noexcept { return __builtin_addressof(*__v); }
  constexpr const T* data() const noexcept { return __builtin_addressof(*__v); }
};
template<class T> single_view(T) -> single_view<T>;

// iota_view
namespace __detail {
// Wide enough for the distance of two values; long is the widest there is.
template<class W> struct __iota_diff { using type = iter_difference_t<W>; };
template<integral W> struct __iota_diff<W> {
  using type = conditional_t<(sizeof(W) < sizeof(int)), int, conditional_t<(sizeof(W) < sizeof(long long)), long long, __int128>>;
};
template<integral W> requires (sizeof(W) == sizeof(long long)) struct __iota_diff<W> { using type = ptrdiff_t; };
template<class I> concept __decrementable = incrementable<I> && requires(I i) {
  { --i } -> same_as<I&>;
  { i-- } -> same_as<I>;
};
template<class I> concept __advanceable = __decrementable<I> && totally_ordered<I> &&
  requires(I i, const I j, const typename __iota_diff<I>::type n) {
    { i += n } -> same_as<I&>;
    { i -= n } -> same_as<I&>;
    I(j + n);
    I(n + j);
    I(j - n);
    j - j;
  };
}
template<weakly_incrementable W, semiregular B = unreachable_sentinel_t>
  requires __ac::__detail::__equality<W, B> && copyable<W>
class iota_view : public view_interface<iota_view<W, B>> {
  W __first = W();
  B __last = B();

  struct __iterator {
    using iterator_concept = conditional_t<__detail::__advanceable<W>, random_access_iterator_tag,
        conditional_t<__detail::__decrementable<W>, bidirectional_iterator_tag,
        conditional_t<incrementable<W>, forward_iterator_tag, input_iterator_tag>>>;
    using iterator_category = input_iterator_tag;
    using value_type = W;
    using difference_type = typename __detail::__iota_diff<W>::type;
    W __v = W();

    constexpr __iterator() = default;
    constexpr explicit __iterator(W v) : __v(__ac::move(v)) {}
    constexpr W operator*() const { return __v; }
    constexpr __iterator& operator++() {
      ++__v;
      return *this;
    }
    constexpr __iterator operator++(int) {
      auto t = *this;
      ++__v;
      return t;
    }
    constexpr __iterator& operator--() requires __detail::__decrementable<W> {
      --__v;
      return *this;
    }
    constexpr __iterator operator--(int) requires __detail::__decrementable<W> {
      auto t = *this;
      --__v;
      return t;
    }
    constexpr __iterator& operator+=(difference_type n) requires __detail::__advanceable<W> {
      __v += static_cast<conditional_t<integral<W>, W, difference_type>>(n);
      return *this;
    }
    constexpr __iterator& operator-=(difference_type n) requires __detail::__advanceable<W> {
      __v -= static_cast<conditional_t<integral<W>, W, difference_type>>(n);
      return *this;
    }
    constexpr W operator[](difference_type n) const requires __detail::__advanceable<W> { return *(*this + n); }
    friend constexpr bool operator==(const __iterator& a, const __iterator& b) { return a.__v == b.__v; }
    friend constexpr bool operator<(const __iterator& a, const __iterator& b) requires totally_ordered<W> {
      return a.__v < b.__v;
    }
    friend constexpr bool operator>(const __iterator& a, const __iterator& b) requires totally_ordered<W> {
      return b < a;
    }
    friend constexpr bool operator<=(const __iterator& a, const __iterator& b) requires totally_ordered<W> {
      return !(b < a);
    }
    friend constexpr bool operator>=(const __iterator& a, const __iterator& b) requires totally_ordered<W> {
      return !(a < b);
    }
    friend constexpr __iterator operator+(__iterator i, difference_type n) requires __detail::__advanceable<W> {
      i += n;
      return i;
    }
    friend constexpr __iterator operator+(difference_type n, __iterator i) requires __detail::__advanceable<W> {
      i += n;
      return i;
    }
    friend constexpr __iterator operator-(__iterator i, difference_type n) requires __detail::__advanceable<W> {
      i -= n;
      return i;
    }
    friend constexpr difference_type operator-(const __iterator& a, const __iterator& b)
        requires __detail::__advanceable<W> {
      if constexpr (integral<W>) return static_cast<difference_type>(a.__v) - static_cast<difference_type>(b.__v);
      else return a.__v - b.__v;
    }
  };
  struct __sentinel {
    B __b = B();
    friend constexpr bool operator==(const __iterator& i, const __sentinel& s) { return i.__v == s.__b; }
    friend constexpr auto operator-(const __iterator& i, const __sentinel& s) requires sized_sentinel_for<B, W> {
      return i.__v - s.__b;
    }
    friend constexpr auto operator-(const __sentinel& s, const __iterator& i) requires sized_sentinel_for<B, W> {
      return s.__b - i.__v;
    }
  };

public:
  constexpr iota_view() requires default_initializable<W> = default;
  constexpr explicit iota_view(W v) : __first(__ac::move(v)) {}
  constexpr explicit iota_view(type_identity_t<W> v, type_identity_t<B> b)
      : __first(__ac::move(v)), __last(__ac::move(b)) {}
  constexpr __iterator begin() const { return __iterator(__first); }
  constexpr auto end() const {
    if constexpr (same_as<W, B>) return __iterator(__last);
    else if constexpr (same_as<B, unreachable_sentinel_t>) return unreachable_sentinel;
    else return __sentinel{__last};
  }
  constexpr auto size() const requires (integral<W> && integral<B>) || sized_sentinel_for<B, W> {
    if constexpr (integral<W>) {
      using U = make_unsigned_t<common_type_t<W, B>>;
      return static_cast<U>(static_cast<U>(__last) - static_cast<U>(__first));
    } else {
      return static_cast<make_unsigned_t<iter_difference_t<W>>>(__last - __first);
    }
  }
};
template<class W, class B>
  requires (!integral<W> || !integral<B> || is_signed_v<W> == is_signed_v<B>)
iota_view(W, B) -> iota_view<W, B>;
template<class W> iota_view(W) -> iota_view<W>;
template<class W, class B> inline constexpr bool enable_borrowed_range<iota_view<W, B>> = true;

// ref_view and owning_view
template<range R> requires is_object_v<R>
class ref_view : public view_interface<ref_view<R>> {
  R* __r;
  static void __bind(R&);
  static void __bind(R&&) = delete;

public:
  template<__detail::__unlike<ref_view> T>
    requires convertible_to<T, R&> && requires { __bind(__ac::declval<T>()); }
  constexpr ref_view(T&& t) : __r(__builtin_addressof(static_cast<R&>(__ac::forward<T>(t)))) {}
  constexpr R& base() const { return *__r; }
  constexpr iterator_t<R> begin() const { return ranges::begin(*__r); }
  constexpr sentinel_t<R> end() const { return ranges::end(*__r); }
  constexpr bool empty() const requires requires(R& r) { ranges::empty(r); } { return ranges::empty(*__r); }
  constexpr auto size() const requires sized_range<R> { return ranges::size(*__r); }
  constexpr auto data() const requires contiguous_range<R> { return ranges::data(*__r); }
};
template<class R> ref_view(R&) -> ref_view<R>;
template<class R> inline constexpr bool enable_borrowed_range<ref_view<R>> = true;
template<range R> requires movable<R> && (!__detail::__is_init_list<R>)
class owning_view : public view_interface<owning_view<R>> {
  R __r = R();

public:
  constexpr owning_view() requires default_initializable<R> = default;
  constexpr owning_view(R&& r) : __r(__ac::move(r)) {}
  owning_view(owning_view&&) = default;
  owning_view& operator=(owning_view&&) = default;
  constexpr R& base() & noexcept { return __r; }
  constexpr const R& base() const& noexcept { return __r; }
  constexpr R&& base() && noexcept { return __ac::move(__r); }
  constexpr iterator_t<R> begin() { return ranges::begin(__r); }
  constexpr sentinel_t<R> end() { return ranges::end(__r); }
  constexpr auto begin() const requires range<const R> { return ranges::begin(__r); }
  constexpr auto end() const requires range<const R> { return ranges::end(__r); }
  constexpr bool empty() requires requires(R& r) { ranges::empty(r); } { return ranges::empty(__r); }
  constexpr bool empty() const requires requires(const R& r) { ranges::empty(r); } { return ranges::empty(__r); }
  constexpr auto size() requires sized_range<R> { return ranges::size(__r); }
  constexpr auto size() const requires sized_range<const R> { return ranges::size(__r); }
  constexpr auto data() requires contiguous_range<R> { return ranges::data(__r); }
  constexpr auto data() const requires contiguous_range<const R> { return ranges::data(__r); }
};
template<class R> inline constexpr bool enable_borrowed_range<owning_view<R>> = enable_borrowed_range<R>;

struct __all_fn : range_adaptor_closure<__all_fn> {
  template<viewable_range R> constexpr auto operator()(R&& r) const {
    if constexpr (view<decay_t<R>>) return decay_t<R>(__ac::forward<R>(r));
    else if constexpr (is_lvalue_reference_v<R>) return ref_view(r);
    else return owning_view<remove_cvref_t<R>>(__ac::forward<R>(r));
  }
};
namespace views {
inline constexpr __all_fn all{};
template<viewable_range R> using all_t = decltype(all(__ac::declval<R>()));
}

// filter_view
template<input_range V, class F> requires view<V> && is_object_v<F>
class filter_view : public view_interface<filter_view<V, F>> {
  [[no_unique_address]] V __v = V();
  [[no_unique_address]] __detail::__box<F> __f;
  [[no_unique_address]] __detail::__cache<iterator_t<V>> __begin;
  constexpr iterator_t<V> __find(iterator_t<V> i) {
    auto s = ranges::end(__v);
    while (i != s && !__detail::__invoke(*__f, *i))
      ++i;
    return i;
  }

  struct __iterator : __detail::__category<iterator_t<V>, bidirectional_iterator_tag> {
    using iterator_concept = conditional_t<bidirectional_range<V>, bidirectional_iterator_tag,
        conditional_t<forward_range<V>, forward_iterator_tag, input_iterator_tag>>;
    using value_type = range_value_t<V>;
    using difference_type = range_difference_t<V>;
    iterator_t<V> __i = iterator_t<V>();
    filter_view* __p = nullptr;

    constexpr __iterator() requires default_initializable<iterator_t<V>> = default;
    constexpr __iterator(filter_view& p, iterator_t<V> i) : __i(__ac::move(i)), __p(__builtin_addressof(p)) {}
    constexpr const iterator_t<V>& base() const& noexcept { return __i; }
    constexpr iterator_t<V> base() && { return __ac::move(__i); }
    constexpr range_reference_t<V> operator*() const { return *__i; }
    constexpr iterator_t<V> operator->() const requires __detail::__arrow<iterator_t<V>> && copyable<iterator_t<V>> {
      return __i;
    }
    constexpr __iterator& operator++() {
      __i = __p->__find(__ac::move(++__i));
      return *this;
    }
    constexpr auto operator++(int) {
      if constexpr (forward_range<V>) {
        auto t = *this;
        ++*this;
        return t;
      } else {
        ++*this;
      }
    }
    constexpr __iterator& operator--() requires bidirectional_range<V> {
      do
        --__i;
      while (!__detail::__invoke(*__p->__f, *__i));
      return *this;
    }
    constexpr __iterator operator--(int) requires bidirectional_range<V> {
      auto t = *this;
      --*this;
      return t;
    }
    friend constexpr bool operator==(const __iterator& a, const __iterator& b)
        requires equality_comparable<iterator_t<V>> {
      return a.__i == b.__i;
    }
    friend constexpr range_rvalue_reference_t<V> iter_move(const __iterator& i) { return ranges::iter_move(i.__i); }
    friend constexpr void iter_swap(const __iterator& a, const __iterator& b)
        requires indirectly_swappable<iterator_t<V>> {
      ranges::iter_swap(a.__i, b.__i);
    }
  };
  struct __sentinel {
    sentinel_t<V> __s = sentinel_t<V>();
    constexpr sentinel_t<V> base() const { return __s; }
    friend constexpr bool operator==(const __iterator& i, const __sentinel& s) { return i.__i == s.__s; }
  };

public:
  constexpr filter_view() requires default_initializable<V> && default_initializable<F> = default;
  constexpr explicit filter_view(V v, F f) : __v(__ac::move(v)), __f(__ac::move(f)) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr const F& pred() const { return *__f; }
  constexpr __iterator begin() {
    if constexpr (forward_range<V>) {
      if (!__begin.__i)
        __begin.__i.emplace(__find(ranges::begin(__v)));
      return {*this, *__begin.__i};
    } else {
      return {*this, __find(ranges::begin(__v))};
    }
  }
  constexpr auto end() {
    if constexpr (common_range<V>) return __iterator(*this, ranges::end(__v));
    else return __sentinel{ranges::end(__v)};
  }
};
template<class R, class F> filter_view(R&&, F) -> filter_view<views::all_t<R>, F>;

// transform_view
template<input_range V, copy_constructible F> requires view<V> && is_object_v<F> && invocable<F&, range_reference_t<V>>
class transform_view : public view_interface<transform_view<V, F>> {
  [[no_unique_address]] V __v = V();
  [[no_unique_address]] __detail::__box<F> __f;

  template<class I, class Ref, bool = forward_iterator<I>> struct __cat {};
  template<class I, class Ref> struct __cat<I, Ref, true> {
    using iterator_category = conditional_t<is_reference_v<Ref>,
        typename __detail::__capped_category<I, random_access_iterator_tag>::type, input_iterator_tag>;
  };
  template<bool Const> struct __sentinel;
  template<bool Const>
  struct __iterator : __cat<iterator_t<__detail::__maybe_const<Const, V>>,
                            invoke_result_t<__detail::__maybe_const<Const, F>&,
                                            range_reference_t<__detail::__maybe_const<Const, V>>>> {
    using Base = __detail::__maybe_const<Const, V>;
    using Parent = __detail::__maybe_const<Const, transform_view>;
    using I = iterator_t<Base>;
    using iterator_concept = conditional_t<random_access_range<Base>, random_access_iterator_tag,
        conditional_t<bidirectional_range<Base>, bidirectional_iterator_tag,
        conditional_t<forward_range<Base>, forward_iterator_tag, input_iterator_tag>>>;
    using value_type = remove_cvref_t<invoke_result_t<__detail::__maybe_const<Const, F>&, range_reference_t<Base>>>;
    using difference_type = range_difference_t<Base>;
    I __i = I();
    Parent* __p = nullptr;

    constexpr __iterator() requires default_initializable<I> = default;
    constexpr __iterator(Parent& p, I i) : __i(__ac::move(i)), __p(__builtin_addressof(p)) {}
    constexpr __iterator(__iterator<!Const> o) requires Const && convertible_to<iterator_t<V>, I>
        : __i(__ac::move(o.__i)), __p(o.__p) {}
    constexpr const I& base() const& noexcept { return __i; }
    constexpr I base() && { return __ac::move(__i); }
    constexpr decltype(auto) operator*() const { return __detail::__invoke(*__p->__f, *__i); }
    constexpr __iterator& operator++() {
      ++__i;
      return *this;
    }
    constexpr auto operator++(int) {
      if constexpr (forward_range<Base>) {
        auto t = *this;
        ++__i;
        return t;
      } else {
        ++__i;
      }
    }
    constexpr __iterator& operator--() requires bidirectional_range<Base> {
      --__i;
      return *this;
    }
    constexpr __iterator operator--(int) requires bidirectional_range<Base> {
      auto t = *this;
      --__i;
      return t;
    }
    constexpr __iterator& operator+=(difference_type n) requires random_access_range<Base> {
      __i += n;
      return *this;
    }
    constexpr __iterator& operator-=(difference_type n) requires random_access_range<Base> {
      __i -= n;
      return *this;
    }
    constexpr decltype(auto) operator[](difference_type n) const requires random_access_range<Base> {
      return __detail::__invoke(*__p->__f, __i[n]);
    }
    friend constexpr bool operator==(const __iterator& a, const __iterator& b) requires equality_comparable<I> {
      return a.__i == b.__i;
    }
    friend constexpr bool operator<(const __iterator& a, const __iterator& b) requires random_access_range<Base> {
      return a.__i < b.__i;
    }
    friend constexpr bool operator>(const __iterator& a, const __iterator& b) requires random_access_range<Base> {
      return b < a;
    }
    friend constexpr bool operator<=(const __iterator& a, const __iterator& b) requires random_access_range<Base> {
      return !(b < a);
    }
    friend constexpr bool operator>=(const __iterator& a, const __iterator& b) requires random_access_range<Base> {
      return !(a < b);
    }
    friend constexpr __iterator operator+(__iterator i, difference_type n) requires random_access_range<Base> {
      return i += n;
    }
    friend constexpr __iterator operator+(difference_type n, __iterator i) requires random_access_range<Base> {
      return i += n;
    }
    friend constexpr __iterator operator-(__iterator i, difference_type n) requires random_access_range<Base> {
      return i -= n;
    }
    friend constexpr difference_type operator-(const __iterator& a, const __iterator& b)
        requires sized_sentinel_for<I, I> {
      return a.__i - b.__i;
    }
  };
  template<bool Const> struct __sentinel {
    using Base = __detail::__maybe_const<Const, V>;
    sentinel_t<Base> __s = sentinel_t<Base>();
    constexpr sentinel_t<Base> base() const { return __s; }
    friend constexpr bool operator==(const __iterator<Const>& i, const __sentinel& s) { return i.__i == s.__s; }
    friend constexpr range_difference_t<Base> operator-(const __iterator<Const>& i, const __sentinel& s)
        requires sized_sentinel_for<sentinel_t<Base>, iterator_t<Base>> {
      return i.__i - s.__s;
    }
    friend constexpr range_difference_t<Base> operator-(const __sentinel& s, const __iterator<Const>& i)
        requires sized_sentinel_for<sentinel_t<Base>, iterator_t<Base>> {
      return s.__s - i.__i;
    }
  };

public:
  constexpr transform_view() requires default_initializable<V> && default_initializable<F> = default;
  constexpr explicit transform_view(V v, F f) : __v(__ac::move(v)), __f(__ac::move(f)) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr __iterator<false> begin() { return {*this, ranges::begin(__v)}; }
  constexpr __iterator<true> begin() const
      requires range<const V> && invocable<const F&, range_reference_t<const V>> {
    return {*this, ranges::begin(__v)};
  }
  constexpr auto end() {
    if constexpr (common_range<V>) return __iterator<false>(*this, ranges::end(__v));
    else return __sentinel<false>{ranges::end(__v)};
  }
  constexpr auto end() const requires range<const V> && invocable<const F&, range_reference_t<const V>> {
    if constexpr (common_range<const V>) return __iterator<true>(*this, ranges::end(__v));
    else return __sentinel<true>{ranges::end(__v)};
  }
  constexpr auto size() requires sized_range<V> { return ranges::size(__v); }
  constexpr auto size() const requires sized_range<const V> { return ranges::size(__v); }
};
template<class R, class F> transform_view(R&&, F) -> transform_view<views::all_t<R>, F>;

// take_view
template<view V>
class take_view : public view_interface<take_view<V>> {
  [[no_unique_address]] V __v = V();
  range_difference_t<V> __n = 0;
  template<bool Const> struct __sentinel {
    using Base = __detail::__maybe_const<Const, V>;
    sentinel_t<Base> __s = sentinel_t<Base>();
    constexpr sentinel_t<Base> base() const { return __s; }
    friend constexpr bool operator==(const counted_iterator<iterator_t<Base>>& i, const __sentinel& s) {
      return i.count() == 0 || i.base() == s.__s;
    }
  };
  template<class S> static constexpr auto __first(S& v, range_difference_t<V> n) {
    using B = decltype(ranges::begin(v));
    if constexpr (sized_range<S>) {
      range_difference_t<V> k = ranges::distance(v);
      if (k > n)
        k = n;
      if constexpr (random_access_range<S>) return ranges::begin(v);
      else return counted_iterator<B>(ranges::begin(v), k);
    } else {
      return counted_iterator<B>(ranges::begin(v), n);
    }
  }
  template<bool Const, class S> static constexpr auto __stop(S& v, range_difference_t<V> n) {
    if constexpr (sized_range<S>) {
      if constexpr (random_access_range<S>) {
        range_difference_t<V> k = ranges::distance(v);
        return ranges::begin(v) + (k < n ? k : n);
      } else {
        return default_sentinel;
      }
    } else {
      return __sentinel<Const>{ranges::end(v)};
    }
  }

public:
  constexpr take_view() requires default_initializable<V> = default;
  constexpr explicit take_view(V v, range_difference_t<V> n) : __v(__ac::move(v)), __n(n) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr auto begin() requires (!__detail::__simple_view<V>) { return __first(__v, __n); }
  constexpr auto begin() const requires range<const V> { return __first(__v, __n); }
  constexpr auto end() requires (!__detail::__simple_view<V>) { return __stop<false>(__v, __n); }
  constexpr auto end() const requires range<const V> { return __stop<true>(__v, __n); }
  constexpr auto size() requires sized_range<V> {
    auto k = ranges::size(__v);
    return k < static_cast<decltype(k)>(__n) ? k : static_cast<decltype(k)>(__n);
  }
  constexpr auto size() const requires sized_range<const V> {
    auto k = ranges::size(__v);
    return k < static_cast<decltype(k)>(__n) ? k : static_cast<decltype(k)>(__n);
  }
};
template<class R> take_view(R&&, range_difference_t<R>) -> take_view<views::all_t<R>>;
template<class V> inline constexpr bool enable_borrowed_range<take_view<V>> = enable_borrowed_range<V>;

// take_while_view
template<view V, class F> requires input_range<V> && is_object_v<F>
class take_while_view : public view_interface<take_while_view<V, F>> {
  [[no_unique_address]] V __v = V();
  [[no_unique_address]] __detail::__box<F> __f;
  template<bool Const> struct __sentinel {
    using Base = __detail::__maybe_const<Const, V>;
    sentinel_t<Base> __s = sentinel_t<Base>();
    const F* __p = nullptr;
    constexpr sentinel_t<Base> base() const { return __s; }
    friend constexpr bool operator==(const iterator_t<Base>& i, const __sentinel& s) {
      return i == s.__s || !__detail::__invoke(*s.__p, *i);
    }
  };

public:
  constexpr take_while_view() requires default_initializable<V> && default_initializable<F> = default;
  constexpr explicit take_while_view(V v, F f) : __v(__ac::move(v)), __f(__ac::move(f)) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr const F& pred() const { return *__f; }
  constexpr auto begin() requires (!__detail::__simple_view<V>) { return ranges::begin(__v); }
  constexpr auto begin() const requires range<const V> { return ranges::begin(__v); }
  constexpr auto end() requires (!__detail::__simple_view<V>) {
    return __sentinel<false>{ranges::end(__v), __builtin_addressof(*__f)};
  }
  constexpr auto end() const requires range<const V> {
    return __sentinel<true>{ranges::end(__v), __builtin_addressof(*__f)};
  }
};
template<class R, class F> take_while_view(R&&, F) -> take_while_view<views::all_t<R>, F>;

// drop_view
template<view V>
class drop_view : public view_interface<drop_view<V>> {
  static constexpr bool __direct = random_access_range<V> && sized_range<V>;
  [[no_unique_address]] V __v = V();
  range_difference_t<V> __n = 0;
  [[no_unique_address]] __detail::__cache<iterator_t<V>> __begin;

public:
  constexpr drop_view() requires default_initializable<V> = default;
  constexpr explicit drop_view(V v, range_difference_t<V> n) : __v(__ac::move(v)), __n(n) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr auto begin() requires (!(__detail::__simple_view<V> && __direct)) {
    if constexpr (forward_range<V> && !__direct) {
      if (!__begin.__i)
        __begin.__i.emplace(ranges::next(ranges::begin(__v), __n, ranges::end(__v)));
      return *__begin.__i;
    } else {
      return ranges::next(ranges::begin(__v), __n, ranges::end(__v));
    }
  }
  constexpr auto begin() const requires random_access_range<const V> && sized_range<const V> {
    return ranges::next(ranges::begin(__v), __n, ranges::end(__v));
  }
  constexpr auto end() requires (!__detail::__simple_view<V>) { return ranges::end(__v); }
  constexpr auto end() const requires range<const V> { return ranges::end(__v); }
  constexpr auto size() requires sized_range<V> {
    auto k = ranges::size(__v);
    auto n = static_cast<decltype(k)>(__n);
    return k < n ? decltype(k)(0) : static_cast<decltype(k)>(k - n);
  }
  constexpr auto size() const requires sized_range<const V> {
    auto k = ranges::size(__v);
    auto n = static_cast<decltype(k)>(__n);
    return k < n ? decltype(k)(0) : static_cast<decltype(k)>(k - n);
  }
};
template<class R> drop_view(R&&, range_difference_t<R>) -> drop_view<views::all_t<R>>;
template<class V> inline constexpr bool enable_borrowed_range<drop_view<V>> = enable_borrowed_range<V>;

// drop_while_view
template<view V, class F> requires input_range<V> && is_object_v<F>
class drop_while_view : public view_interface<drop_while_view<V, F>> {
  [[no_unique_address]] V __v = V();
  [[no_unique_address]] __detail::__box<F> __f;
  [[no_unique_address]] __detail::__cache<iterator_t<V>> __begin;
  constexpr iterator_t<V> __find() {
    auto i = ranges::begin(__v);
    auto s = ranges::end(__v);
    while (i != s && __detail::__invoke(*__f, *i))
      ++i;
    return i;
  }

public:
  constexpr drop_while_view() requires default_initializable<V> && default_initializable<F> = default;
  constexpr explicit drop_while_view(V v, F f) : __v(__ac::move(v)), __f(__ac::move(f)) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr const F& pred() const { return *__f; }
  constexpr iterator_t<V> begin() {
    if constexpr (forward_range<V>) {
      if (!__begin.__i)
        __begin.__i.emplace(__find());
      return *__begin.__i;
    } else {
      return __find();
    }
  }
  constexpr sentinel_t<V> end() { return ranges::end(__v); }
};
template<class R, class F> drop_while_view(R&&, F) -> drop_while_view<views::all_t<R>, F>;
template<class V, class F>
inline constexpr bool enable_borrowed_range<drop_while_view<V, F>> = enable_borrowed_range<V>;

// join_view
template<input_range V> requires view<V> && input_range<range_reference_t<V>>
class join_view : public view_interface<join_view<V>> {
  // Inner ranges that are values have to be kept while they are read.
  template<class B> static constexpr bool __by_ref = is_reference_v<range_reference_t<B>>;
  struct __none {};
  [[no_unique_address]] V __v = V();
  [[no_unique_address]] conditional_t<__by_ref<V>, __none,
                                      __detail::__cache<remove_cv_t<range_reference_t<V>>>> __kept;

  template<class B, bool Fwd> struct __cat {};
  template<class B> struct __cat<B, true> {
    using __outer = __detail::__iter_cat<iterator_t<B>>;
    using __inner = __detail::__iter_cat<iterator_t<range_reference_t<B>>>;
    using iterator_category = conditional_t<
        derived_from<__outer, bidirectional_iterator_tag> && derived_from<__inner, bidirectional_iterator_tag> &&
            common_range<range_reference_t<B>>, bidirectional_iterator_tag,
        conditional_t<derived_from<__outer, forward_iterator_tag> && derived_from<__inner, forward_iterator_tag>,
                      forward_iterator_tag, input_iterator_tag>>;
  };
  template<class B> static constexpr bool __forward =
      __by_ref<B> && forward_range<B> && forward_range<range_reference_t<B>>;
  template<class B> static constexpr bool __bidirectional =
      __by_ref<B> && bidirectional_range<B> && bidirectional_range<range_reference_t<B>> &&
      common_range<range_reference_t<B>>;
  template<bool Const> struct __sentinel;
  template<bool Const>
  struct __iterator : __cat<__detail::__maybe_const<Const, V>, __forward<__detail::__maybe_const<Const, V>>> {
    using Base = __detail::__maybe_const<Const, V>;
    using Parent = __detail::__maybe_const<Const, join_view>;
    using Outer = iterator_t<Base>;
    using Inner = iterator_t<range_reference_t<Base>>;
    using iterator_concept = conditional_t<__bidirectional<Base>, bidirectional_iterator_tag,
                                           conditional_t<__forward<Base>, forward_iterator_tag, input_iterator_tag>>;
    using value_type = range_value_t<range_reference_t<Base>>;
    using difference_type = common_type_t<range_difference_t<Base>, range_difference_t<range_reference_t<Base>>>;
    Outer __o = Outer();
    optional<Inner> __i;
    Parent* __p = nullptr;

    constexpr __iterator() = default;
    constexpr __iterator(Parent& p, Outer o) : __o(__ac::move(o)), __p(__builtin_addressof(p)) { __settle(); }
    constexpr __iterator(__iterator<!Const> o) requires Const && convertible_to<iterator_t<V>, Outer>
        : __o(__ac::move(o.__o)), __p(o.__p) {
      if (o.__i)
        __i.emplace(__ac::move(*o.__i));
    }
    constexpr decltype(auto) __row() const {
      if constexpr (__by_ref<Base>) return *__o;
      else return (*__p->__kept.__i);
    }
    // Goes on to an inner range that is not empty.
    constexpr void __settle() {
      for (; __o != ranges::end(__p->__v); ++__o) {
        if constexpr (!__by_ref<Base>)
          __p->__kept.__i = *__o;
        auto&& r = __row();
        __i.emplace(ranges::begin(r));
        if (*__i != ranges::end(r))
          return;
      }
      __i.reset();
    }
    constexpr decltype(auto) operator*() const { return **__i; }
    constexpr Inner operator->() const requires __detail::__arrow<Inner> && copyable<Inner> { return *__i; }
    constexpr __iterator& operator++() {
      if (++*__i == ranges::end(__row())) {
        ++__o;
        __settle();
      }
      return *this;
    }
    constexpr auto operator++(int) {
      if constexpr (__forward<Base>) {
        auto t = *this;
        ++*this;
        return t;
      } else {
        ++*this;
      }
    }
    constexpr __iterator& operator--() requires __bidirectional<Base> {
      if (!__i) {
        --__o;
        __i.emplace(ranges::end(*__o));
      }
      while (*__i == ranges::begin(*__o)) {
        --__o;
        __i.emplace(ranges::end(*__o));
      }
      --*__i;
      return *this;
    }
    constexpr __iterator operator--(int) requires __bidirectional<Base> {
      auto t = *this;
      --*this;
      return t;
    }
    friend constexpr bool operator==(const __iterator& a, const __iterator& b)
        requires __by_ref<Base> && equality_comparable<Outer> && equality_comparable<Inner> {
      return a.__o == b.__o && a.__i == b.__i;
    }
    friend constexpr decltype(auto) iter_move(const __iterator& i) { return ranges::iter_move(*i.__i); }
  };
  template<bool Const> struct __sentinel {
    using Base = __detail::__maybe_const<Const, V>;
    sentinel_t<Base> __s = sentinel_t<Base>();
    friend constexpr bool operator==(const __iterator<Const>& i, const __sentinel& s) { return i.__o == s.__s; }
  };
  template<bool Const, class S> static constexpr auto __stop(S& self) {
    using Base = __detail::__maybe_const<Const, V>;
    if constexpr (__forward<Base> && common_range<Base> && common_range<range_reference_t<Base>>)
      return __iterator<Const>(self, ranges::end(self.__v));
    else
      return __sentinel<Const>{ranges::end(self.__v)};
  }

public:
  constexpr join_view() requires default_initializable<V> = default;
  constexpr explicit join_view(V v) : __v(__ac::move(v)) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr auto begin() { return __iterator<__detail::__simple_view<V> && __by_ref<V>>(*this, ranges::begin(__v)); }
  constexpr auto begin() const requires input_range<const V> && __by_ref<const V> {
    return __iterator<true>(*this, ranges::begin(__v));
  }
  constexpr auto end() { return __stop<__detail::__simple_view<V> && __by_ref<V>>(*this); }
  constexpr auto end() const requires input_range<const V> && __by_ref<const V> { return __stop<true>(*this); }
};
template<class R> explicit join_view(R&&) -> join_view<views::all_t<R>>;

// split_view
template<forward_range V, forward_range P> requires view<V> && view<P>
class split_view : public view_interface<split_view<V, P>> {
  [[no_unique_address]] V __v = V();
  [[no_unique_address]] P __pat = P();
  using __piece = subrange<iterator_t<V>>;
  [[no_unique_address]] __detail::__cache<__piece> __begin;
  constexpr __piece __find(iterator_t<V> i) {
    auto s = ranges::end(__v);
    for (;; ++i) {
      auto a = i;
      auto b = ranges::begin(__pat);
      auto t = ranges::end(__pat);
      for (;; ++a, (void)++b) {
        if (b == t) {
          if (i == s || a != i)
            return {i, a};
          // An empty pattern stands after each element.
          ++a;
          return {a, a};
        }
        if (a == s)
          return {a, a};
        if (!(*a == *b))
          break;
      }
    }
  }

  struct __iterator {
    using iterator_concept = forward_iterator_tag;
    using iterator_category = input_iterator_tag;
    using value_type = __piece;
    using difference_type = range_difference_t<V>;
    split_view* __p = nullptr;
    iterator_t<V> __i = iterator_t<V>();
    __piece __next;
    bool __trailing = false;     // an empty piece follows the last pattern

    constexpr __iterator() = default;
    constexpr __iterator(split_view& p, iterator_t<V> i, __piece n)
        : __p(__builtin_addressof(p)), __i(__ac::move(i)), __next(__ac::move(n)) {}
    constexpr iterator_t<V> base() const { return __i; }
    constexpr value_type operator*() const { return {__i, __next.begin()}; }
    constexpr __iterator& operator++() {
      __i = __next.begin();
      if (__i != ranges::end(__p->__v)) {
        __i = __next.end();
        if (__i == ranges::end(__p->__v)) {
          __trailing = true;
          __next = {__i, __i};
        } else {
          __next = __p->__find(__i);
        }
      } else {
        __trailing = false;
      }
      return *this;
    }
    constexpr __iterator operator++(int) {
      auto t = *this;
      ++*this;
      return t;
    }
    friend constexpr bool operator==(const __iterator& a, const __iterator& b) {
      return a.__i == b.__i && a.__trailing == b.__trailing;
    }
  };
  struct __sentinel {
    sentinel_t<V> __s = sentinel_t<V>();
    friend constexpr bool operator==(const __iterator& i, const __sentinel& s) {
      return i.__i == s.__s && !i.__trailing;
    }
  };

public:
  constexpr split_view() requires default_initializable<V> && default_initializable<P> = default;
  constexpr explicit split_view(V v, P p) : __v(__ac::move(v)), __pat(__ac::move(p)) {}
  template<forward_range R>
    requires constructible_from<V, views::all_t<R>> && constructible_from<P, single_view<range_value_t<R>>>
  constexpr explicit split_view(R&& r, range_value_t<R> e)
      : __v(views::all(__ac::forward<R>(r))), __pat(single_view<range_value_t<R>>(__ac::move(e))) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr __iterator begin() {
    if (!__begin.__i)
      __begin.__i.emplace(__find(ranges::begin(__v)));
    return {*this, ranges::begin(__v), *__begin.__i};
  }
  constexpr auto end() {
    if constexpr (common_range<V>) return __iterator(*this, ranges::end(__v), {});
    else return __sentinel{ranges::end(__v)};
  }
};
template<class R, class P> split_view(R&&, P&&) -> split_view<views::all_t<R>, views::all_t<P>>;
template<forward_range R> split_view(R&&, range_value_t<R>) -> split_view<views::all_t<R>, single_view<range_value_t<R>>>;

// common_view
template<view V> requires (!common_range<V> && copyable<iterator_t<V>>)
class common_view : public view_interface<common_view<V>> {
  [[no_unique_address]] V __v = V();
  template<class S> static constexpr auto __first(S& v) {
    if constexpr (random_access_range<S> && sized_range<S>) return ranges::begin(v);
    else return common_iterator<iterator_t<S>, sentinel_t<S>>(ranges::begin(v));
  }
  template<class S> static constexpr auto __stop(S& v) {
    if constexpr (random_access_range<S> && sized_range<S>) return ranges::begin(v) + ranges::distance(v);
    else return common_iterator<iterator_t<S>, sentinel_t<S>>(ranges::end(v));
  }

public:
  constexpr common_view() requires default_initializable<V> = default;
  constexpr explicit common_view(V v) : __v(__ac::move(v)) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr auto begin() requires (!__detail::__simple_view<V>) { return __first(__v); }
  constexpr auto begin() const requires range<const V> { return __first(__v); }
  constexpr auto end() requires (!__detail::__simple_view<V>) { return __stop(__v); }
  constexpr auto end() const requires range<const V> { return __stop(__v); }
  constexpr auto size() requires sized_range<V> { return ranges::size(__v); }
  constexpr auto size() const requires sized_range<const V> { return ranges::size(__v); }
};
template<class R> common_view(R&&) -> common_view<views::all_t<R>>;
template<class V> inline constexpr bool enable_borrowed_range<common_view<V>> = enable_borrowed_range<V>;

// reverse_view
template<view V> requires bidirectional_range<V>
class reverse_view : public view_interface<reverse_view<V>> {
  [[no_unique_address]] V __v = V();
  [[no_unique_address]] __detail::__cache<iterator_t<V>> __end;

public:
  constexpr reverse_view() requires default_initializable<V> = default;
  constexpr explicit reverse_view(V v) : __v(__ac::move(v)) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr reverse_iterator<iterator_t<V>> begin() {
    if constexpr (common_range<V>) {
      return __ac::make_reverse_iterator(ranges::end(__v));
    } else {
      if (!__end.__i)
        __end.__i.emplace(ranges::next(ranges::begin(__v), ranges::end(__v)));
      return __ac::make_reverse_iterator(*__end.__i);
    }
  }
  constexpr auto begin() const requires common_range<const V> { return __ac::make_reverse_iterator(ranges::end(__v)); }
  constexpr reverse_iterator<iterator_t<V>> end() { return __ac::make_reverse_iterator(ranges::begin(__v)); }
  constexpr auto end() const requires common_range<const V> { return __ac::make_reverse_iterator(ranges::begin(__v)); }
  constexpr auto size() requires sized_range<V> { return ranges::size(__v); }
  constexpr auto size() const requires sized_range<const V> { return ranges::size(__v); }
};
template<class R> reverse_view(R&&) -> reverse_view<views::all_t<R>>;
template<class V> inline constexpr bool enable_borrowed_range<reverse_view<V>> = enable_borrowed_range<V>;

// elements_view
namespace __detail {
template<class T, size_t N> concept __has_element = requires(T t) {
  typename tuple_size<T>::type;
  requires N < tuple_size_v<T>;
  typename tuple_element_t<N, T>;
};
}
template<input_range V, size_t N> requires view<V> && __detail::__has_element<remove_cvref_t<range_reference_t<V>>, N>
class elements_view : public view_interface<elements_view<V, N>> {
  [[no_unique_address]] V __v = V();

  template<class I, bool = forward_iterator<I>> struct __cat {};
  template<class I> struct __cat<I, true> {
    using iterator_category = conditional_t<is_reference_v<iter_reference_t<I>>,
        typename __detail::__capped_category<I, random_access_iterator_tag>::type, input_iterator_tag>;
  };
  template<bool Const>
  struct __iterator : __cat<iterator_t<__detail::__maybe_const<Const, V>>> {
    using Base = __detail::__maybe_const<Const, V>;
    using I = iterator_t<Base>;
    using iterator_concept = conditional_t<random_access_range<Base>, random_access_iterator_tag,
        conditional_t<bidirectional_range<Base>, bidirectional_iterator_tag,
        conditional_t<forward_range<Base>, forward_iterator_tag, input_iterator_tag>>>;
    using value_type = remove_cvref_t<tuple_element_t<N, range_value_t<Base>>>;
    using difference_type = range_difference_t<Base>;
    I __i = I();

    constexpr __iterator() requires default_initializable<I> = default;
    constexpr explicit __iterator(I i) : __i(__ac::move(i)) {}
    constexpr __iterator(__iterator<!Const> o) requires Const && convertible_to<iterator_t<V>, I>
        : __i(__ac::move(o.__i)) {}
    constexpr const I& base() const& noexcept { return __i; }
    constexpr I base() && { return __ac::move(__i); }
    static constexpr decltype(auto) __get(const I& i) {
      if constexpr (is_reference_v<range_reference_t<Base>>) {
        return __ac::get<N>(*i);
      } else {
        using E = remove_cv_t<tuple_element_t<N, range_reference_t<Base>>>;
        return static_cast<E>(__ac::get<N>(*i));
      }
    }
    constexpr decltype(auto) operator*() const { return __get(__i); }
    constexpr __iterator& operator++() {
      ++__i;
      return *this;
    }
    constexpr auto operator++(int) {
      if constexpr (forward_range<Base>) {
        auto t = *this;
        ++__i;
        return t;
      } else {
        ++__i;
      }
    }
    constexpr __iterator& operator--() requires bidirectional_range<Base> {
      --__i;
      return *this;
    }
    constexpr __iterator operator--(int) requires bidirectional_range<Base> {
      auto t = *this;
      --__i;
      return t;
    }
    constexpr __iterator& operator+=(difference_type n) requires random_access_range<Base> {
      __i += n;
      return *this;
    }
    constexpr __iterator& operator-=(difference_type n) requires random_access_range<Base> {
      __i -= n;
      return *this;
    }
    constexpr decltype(auto) operator[](difference_type n) const requires random_access_range<Base> {
      return __get(__i + n);
    }
    friend constexpr bool operator==(const __iterator& a, const __iterator& b) requires equality_comparable<I> {
      return a.__i == b.__i;
    }
    friend constexpr bool operator<(const __iterator& a, const __iterator& b) requires random_access_range<Base> {
      return a.__i < b.__i;
    }
    friend constexpr bool operator>(const __iterator& a, const __iterator& b) requires random_access_range<Base> {
      return b < a;
    }
    friend constexpr bool operator<=(const __iterator& a, const __iterator& b) requires random_access_range<Base> {
      return !(b < a);
    }
    friend constexpr bool operator>=(const __iterator& a, const __iterator& b) requires random_access_range<Base> {
      return !(a < b);
    }
    friend constexpr __iterator operator+(__iterator i, difference_type n) requires random_access_range<Base> {
      return i += n;
    }
    friend constexpr __iterator operator+(difference_type n, __iterator i) requires random_access_range<Base> {
      return i += n;
    }
    friend constexpr __iterator operator-(__iterator i, difference_type n) requires random_access_range<Base> {
      return i -= n;
    }
    friend constexpr difference_type operator-(const __iterator& a, const __iterator& b)
        requires sized_sentinel_for<I, I> {
      return a.__i - b.__i;
    }
  };
  template<bool Const> struct __sentinel {
    using Base = __detail::__maybe_const<Const, V>;
    sentinel_t<Base> __s = sentinel_t<Base>();
    constexpr sentinel_t<Base> base() const { return __s; }
    friend constexpr bool operator==(const __iterator<Const>& i, const __sentinel& s) { return i.__i == s.__s; }
    friend constexpr range_difference_t<Base> operator-(const __iterator<Const>& i, const __sentinel& s)
        requires sized_sentinel_for<sentinel_t<Base>, iterator_t<Base>> {
      return i.__i - s.__s;
    }
    friend constexpr range_difference_t<Base> operator-(const __sentinel& s, const __iterator<Const>& i)
        requires sized_sentinel_for<sentinel_t<Base>, iterator_t<Base>> {
      return s.__s - i.__i;
    }
  };
  template<bool Const, class S> static constexpr auto __stop(S& v) {
    if constexpr (common_range<S>) return __iterator<Const>(ranges::end(v));
    else return __sentinel<Const>{ranges::end(v)};
  }

public:
  constexpr elements_view() requires default_initializable<V> = default;
  constexpr explicit elements_view(V v) : __v(__ac::move(v)) {}
  constexpr V base() const& requires copy_constructible<V> { return __v; }
  constexpr V base() && { return __ac::move(__v); }
  constexpr auto begin() requires (!__detail::__simple_view<V>) { return __iterator<false>(ranges::begin(__v)); }
  constexpr auto begin() const requires range<const V> { return __iterator<true>(ranges::begin(__v)); }
  constexpr auto end() requires (!__detail::__simple_view<V>) { return __stop<false>(__v); }
  constexpr auto end() const requires range<const V> { return __stop<true>(__v); }
  constexpr auto size() requires sized_range<V> { return ranges::size(__v); }
  constexpr auto size() const requires sized_range<const V> { return ranges::size(__v); }
};
template<class V, size_t N>
inline constexpr bool enable_borrowed_range<elements_view<V, N>> = enable_borrowed_range<V>;
template<class R> using keys_view = elements_view<R, 0>;
template<class R> using values_view = elements_view<R, 1>;

// istream_view
template<movable T, class C, class Tr = char_traits<C>> requires default_initializable<T>
class basic_istream_view : public view_interface<basic_istream_view<T, C, Tr>> {
  basic_istream<C, Tr>* __in;
  T __value = T();

  struct __iterator {
    using iterator_concept = input_iterator_tag;
    using value_type = T;
    using difference_type = ptrdiff_t;
    basic_istream_view* __p;
    constexpr explicit __iterator(basic_istream_view& p) noexcept : __p(__builtin_addressof(p)) {}
    __iterator(const __iterator&) = delete;
    __iterator(__iterator&&) = default;
    __iterator& operator=(const __iterator&) = delete;
    __iterator& operator=(__iterator&&) = default;
    __iterator& operator++() {
      *__p->__in >> __p->__value;
      return *this;
    }
    void operator++(int) { ++*this; }
    T& operator*() const { return __p->__value; }
    friend bool operator==(const __iterator& i, default_sentinel_t) { return !*i.__p->__in; }
  };

public:
  constexpr explicit basic_istream_view(basic_istream<C, Tr>& in) : __in(__builtin_addressof(in)) {}
  constexpr auto begin() {
    *__in >> __value;
    return __iterator(*this);
  }
  constexpr default_sentinel_t end() const noexcept { return default_sentinel; }
};
template<class T> using istream_view = basic_istream_view<T, char>;
template<class T> using wistream_view = basic_istream_view<T, wchar_t>;

// The adaptors
namespace views {
struct __single_fn {
  template<class T> constexpr auto operator()(T&& t) const { return single_view<decay_t<T>>(__ac::forward<T>(t)); }
};
struct __iota_fn {
  template<class W> constexpr auto operator()(W&& w) const { return iota_view<decay_t<W>>(__ac::forward<W>(w)); }
  template<class W, class B> constexpr auto operator()(W&& w, B&& b) const {
    return iota_view<decay_t<W>, decay_t<B>>(__ac::forward<W>(w), __ac::forward<B>(b));
  }
};
struct __filter_fn : __detail::__adaptor<__filter_fn> {
  using __adaptor::operator();
  template<viewable_range R, class F> constexpr auto operator()(R&& r, F f) const {
    return filter_view<all_t<R>, F>(all(__ac::forward<R>(r)), __ac::move(f));
  }
};
struct __transform_fn : __detail::__adaptor<__transform_fn> {
  using __adaptor::operator();
  template<viewable_range R, class F> constexpr auto operator()(R&& r, F f) const {
    return transform_view<all_t<R>, F>(all(__ac::forward<R>(r)), __ac::move(f));
  }
};
struct __take_while_fn : __detail::__adaptor<__take_while_fn> {
  using __adaptor::operator();
  template<viewable_range R, class F> constexpr auto operator()(R&& r, F f) const {
    return take_while_view<all_t<R>, F>(all(__ac::forward<R>(r)), __ac::move(f));
  }
};
struct __drop_while_fn : __detail::__adaptor<__drop_while_fn> {
  using __adaptor::operator();
  template<viewable_range R, class F> constexpr auto operator()(R&& r, F f) const {
    return drop_while_view<all_t<R>, F>(all(__ac::forward<R>(r)), __ac::move(f));
  }
};
// Parts of these are again of the same type.
template<class T> inline constexpr bool __is_slice = false;
template<class T, size_t N> inline constexpr bool __is_slice<span<T, N>> = true;
template<class C, class Tr> inline constexpr bool __is_slice<basic_string_view<C, Tr>> = true;
template<class W, class B> inline constexpr bool __is_slice<iota_view<W, B>> = true;
template<class I, class S, subrange_kind K> inline constexpr bool __is_slice<subrange<I, S, K>> = true;
template<class T> struct __slice_of { using type = T; };
template<class T, size_t N> struct __slice_of<span<T, N>> { using type = span<T>; };
template<class T> inline constexpr bool __is_empty_view = false;
template<class T> inline constexpr bool __is_empty_view<empty_view<T>> = true;
template<class V, class I> constexpr auto __slice(I i, I j) {
  if constexpr (requires { V(i, j); }) return V(i, j);
  else return V(*i, *j);
}
struct __take_fn : __detail::__adaptor<__take_fn> {
  using __adaptor::operator();
  template<viewable_range R, class N> requires convertible_to<N, range_difference_t<R>>
  constexpr auto operator()(R&& r, N&& count) const {
    using V = remove_cvref_t<R>;
    range_difference_t<R> n = static_cast<range_difference_t<R>>(__ac::forward<N>(count));
    if constexpr (__is_empty_view<V>) {
      return V(r);
    } else if constexpr (__is_slice<V> && random_access_range<V> && sized_range<V> && common_range<V>) {
      auto k = ranges::distance(r);
      return __slice<typename __slice_of<V>::type>(ranges::begin(r), ranges::begin(r) + (k < n ? k : n));
    } else {
      return take_view<all_t<R>>(all(__ac::forward<R>(r)), n);
    }
  }
};
struct __drop_fn : __detail::__adaptor<__drop_fn> {
  using __adaptor::operator();
  template<viewable_range R, class N> requires convertible_to<N, range_difference_t<R>>
  constexpr auto operator()(R&& r, N&& count) const {
    using V = remove_cvref_t<R>;
    range_difference_t<R> n = static_cast<range_difference_t<R>>(__ac::forward<N>(count));
    if constexpr (__is_empty_view<V>) {
      return V(r);
    } else if constexpr (__is_slice<V> && random_access_range<V> && sized_range<V> && common_range<V>) {
      auto k = ranges::distance(r);
      return __slice<typename __slice_of<V>::type>(ranges::begin(r) + (k < n ? k : n), ranges::end(r));
    } else {
      return drop_view<all_t<R>>(all(__ac::forward<R>(r)), n);
    }
  }
};
struct __join_fn : range_adaptor_closure<__join_fn> {
  template<viewable_range R> constexpr auto operator()(R&& r) const {
    return join_view<all_t<R>>(all(__ac::forward<R>(r)));
  }
};
struct __split_fn : __detail::__adaptor<__split_fn> {
  using __adaptor::operator();
  template<viewable_range R, class P> constexpr auto operator()(R&& r, P&& p) const {
    return split_view(__ac::forward<R>(r), __ac::forward<P>(p));
  }
};
struct __counted_fn {
  template<input_or_output_iterator I> constexpr auto operator()(I i, iter_difference_t<I> n) const {
    if constexpr (contiguous_iterator<I>) return span(__ac::to_address(i), static_cast<size_t>(n));
    else if constexpr (random_access_iterator<I>) return subrange(i, i + n);
    else return subrange(counted_iterator(__ac::move(i), n), default_sentinel);
  }
};
struct __common_fn : range_adaptor_closure<__common_fn> {
  template<viewable_range R> constexpr auto operator()(R&& r) const {
    if constexpr (common_range<R>) return all(__ac::forward<R>(r));
    else return common_view<all_t<R>>(all(__ac::forward<R>(r)));
  }
};
template<class T> inline constexpr bool __is_reverse = false;
template<class V> inline constexpr bool __is_reverse<reverse_view<V>> = true;
template<class T> inline constexpr bool __is_reverse_sub = false;
template<class I, subrange_kind K>
inline constexpr bool __is_reverse_sub<subrange<reverse_iterator<I>, reverse_iterator<I>, K>> = true;
struct __reverse_fn : range_adaptor_closure<__reverse_fn> {
  template<viewable_range R> constexpr auto operator()(R&& r) const {
    if constexpr (__is_reverse<remove_cvref_t<R>>) return __ac::forward<R>(r).base();
    else if constexpr (__is_reverse_sub<remove_cvref_t<R>>) return subrange(r.end().base(), r.begin().base());
    else return reverse_view<all_t<R>>(all(__ac::forward<R>(r)));
  }
};
template<size_t N> struct __elements_fn : range_adaptor_closure<__elements_fn<N>> {
  template<viewable_range R> constexpr auto operator()(R&& r) const {
    return elements_view<all_t<R>, N>(all(__ac::forward<R>(r)));
  }
};
template<class T> struct __istream_fn {
  template<class C, class Tr> constexpr auto operator()(basic_istream<C, Tr>& in) const {
    return basic_istream_view<T, C, Tr>(in);
  }
};
template<class T> inline constexpr empty_view<T> empty{};
inline constexpr __single_fn single{};
inline constexpr __iota_fn iota{};
inline constexpr __filter_fn filter{};
inline constexpr __transform_fn transform{};
inline constexpr __take_fn take{};
inline constexpr __take_while_fn take_while{};
inline constexpr __drop_fn drop{};
inline constexpr __drop_while_fn drop_while{};
inline constexpr __join_fn join{};
inline constexpr __split_fn split{};
inline constexpr __counted_fn counted{};
inline constexpr __common_fn common{};
inline constexpr __reverse_fn reverse{};
template<size_t N> inline constexpr __elements_fn<N> elements{};
inline constexpr __elements_fn<0> keys{};
inline constexpr __elements_fn<1> values{};
template<class T> inline constexpr __istream_fn<T> istream{};
}
}
namespace views = ranges::views;

__AC_END

#endif
