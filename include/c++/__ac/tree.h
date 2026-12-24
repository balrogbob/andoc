// The red-black tree under map, set, multimap and multiset. Balancing and
// stepping are in the compiled library.
#ifndef _AC_TREE_H
#define _AC_TREE_H

#include <__ac/algo_base.h>
#include <__ac/ebo.h>
#include <__ac/iterator_base.h>
#include <__ac/node_handle.h>
#include <initializer_list>
#include <new>

__AC_BEGIN
namespace __detail {

// The header node of a tree has the root as parent, the first node as left
// and the last as right; it is what end() points to.
struct __tree_base {
  __tree_base* parent;
  __tree_base* left;
  __tree_base* right;
  bool red;
};
__tree_base* __tree_next(__tree_base* n) noexcept;
__tree_base* __tree_prev(__tree_base* n) noexcept;
// Links n below p, on the left or right, and rebalances.
void __tree_link(__tree_base* n, __tree_base* p, bool left, __tree_base& header) noexcept;
void __tree_unlink(__tree_base* n, __tree_base& header) noexcept;

template<class V>
struct __tree_node : __tree_base {
  union {
    V value;
  };
  __tree_node() {}
  ~__tree_node() {}
};

template<class V, bool Const>
struct __tree_iterator {
  using iterator_category = bidirectional_iterator_tag;
  using value_type = V;
  using difference_type = ptrdiff_t;
  using pointer = conditional_t<Const, const V*, V*>;
  using reference = conditional_t<Const, const V&, V&>;

  __tree_base* __n;

  __tree_iterator() noexcept : __n(nullptr) {}
  explicit __tree_iterator(const __tree_base* n) noexcept
      : __n(const_cast<__tree_base*>(n)) {}
  template<bool C, enable_if_t<Const && !C, int> = 0>
  __tree_iterator(__tree_iterator<V, C> o) noexcept : __n(o.__n) {}

  reference operator*() const noexcept { return static_cast<__tree_node<V>*>(__n)->value; }
  pointer operator->() const noexcept { return __builtin_addressof(**this); }
  __tree_iterator& operator++() noexcept {
    __n = __tree_next(__n);
    return *this;
  }
  __tree_iterator operator++(int) noexcept {
    __tree_iterator t = *this;
    ++*this;
    return t;
  }
  __tree_iterator& operator--() noexcept {
    __n = __tree_prev(__n);
    return *this;
  }
  __tree_iterator operator--(int) noexcept {
    __tree_iterator t = *this;
    --*this;
    return t;
  }
  friend bool operator==(__tree_iterator a, __tree_iterator b) noexcept { return a.__n == b.__n; }
  friend bool operator!=(__tree_iterator a, __tree_iterator b) noexcept { return a.__n != b.__n; }
};

template<class Value, class Key, class KeyOf, class Compare, class Alloc, bool Multi>
class __tree {
protected:
  using Node = __tree_node<Value>;
  using NodeAlloc = typename allocator_traits<Alloc>::template rebind_alloc<Node>;
  using Traits = allocator_traits<NodeAlloc>;
  static constexpr bool __is_set = is_same_v<KeyOf, __key_self>;

public:
  using key_type = Key;
  using value_type = Value;
  using key_compare = Compare;
  using allocator_type = Alloc;
  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using reference = Value&;
  using const_reference = const Value&;
  using pointer = typename allocator_traits<Alloc>::pointer;
  using const_pointer = typename allocator_traits<Alloc>::const_pointer;
  using iterator = __tree_iterator<Value, __is_set>;
  using const_iterator = __tree_iterator<Value, true>;
  using reverse_iterator = __ac::reverse_iterator<iterator>;
  using const_reverse_iterator = __ac::reverse_iterator<const_iterator>;
  using node_type = __node_handle<Node, NodeAlloc, KeyOf>;

protected:
  __tree_base __head;
  size_t __count;
  __ebo<NodeAlloc, 0> __na;
  __ebo<Compare, 1> __cmp;

  void __reset() noexcept {
    __head.parent = nullptr;
    __head.left = __head.right = &__head;
    __head.red = true;
    __count = 0;
  }
  NodeAlloc& __alloc() noexcept { return __na.__get(); }
  const NodeAlloc& __alloc() const noexcept { return __na.__get(); }
  Compare& __comp() noexcept { return __cmp.__get(); }
  const Compare& __comp() const noexcept { return __cmp.__get(); }
  static Node* __node(__tree_base* n) noexcept { return static_cast<Node*>(n); }
  static const Key& __key(const __tree_base* n) noexcept {
    return KeyOf::get(static_cast<const Node*>(n)->value);
  }

  template<class... A>
  Node* __create(A&&... a) {
    Node* n = Traits::allocate(__alloc(), 1);
    ::new (static_cast<void*>(n)) Node;
    __AC_TRY {
      Traits::construct(__alloc(), __builtin_addressof(n->value), static_cast<A&&>(a)...);
    } __AC_CATCH_ALL {
      Traits::deallocate(__alloc(), n, 1);
      __AC_RETHROW;
    }
    return n;
  }
  void __drop(Node* n) noexcept {
    Traits::destroy(__alloc(), __builtin_addressof(n->value));
    Traits::deallocate(__alloc(), n, 1);
  }
  void __drop_subtree(__tree_base* n) noexcept {
    while (n) {
      __drop_subtree(n->right);
      __tree_base* l = n->left;
      __drop(__node(n));
      n = l;
    }
  }

  // Where a new node goes: below p, on the left or not. For unique keys,
  // `found` is the node that already has the key.
  struct __spot {
    __tree_base* p;
    bool left;
    __tree_base* found;
  };
  // Before equivalent keys, if `front`; after them otherwise.
  template<class K>
  __spot __locate(const K& k, bool front = false) const {
    __tree_base* p = const_cast<__tree_base*>(&__head);
    __tree_base* n = __head.parent;
    __tree_base* not_less = nullptr;
    bool left = true;
    while (n) {
      p = n;
      if constexpr (Multi) {
        left = front ? !__comp()(__key(n), k) : __comp()(k, __key(n));
      } else {
        left = __comp()(k, __key(n));
        if (!left)
          not_less = n;  // the greatest node not after k
      }
      n = left ? n->left : n->right;
    }
    if constexpr (!Multi)
      if (not_less && !__comp()(__key(not_less), k))
        return {p, left, not_less};
    return {p, left, nullptr};
  }
  // The same, trying the place just before `hint` first.
  template<class K>
  __spot __locate_hint(const_iterator hint, const K& k) const {
    __tree_base* h = hint.__n;
    auto before = [&](const Key& a, const K& b) {
      return Multi ? !__comp()(b, a) : __comp()(a, b);
    };
    auto after = [&](const Key& a, const K& b) {
      return Multi ? !__comp()(a, b) : __comp()(b, a);
    };
    if (__count) {
      if (h == &__head) {
        if (before(__key(__head.right), k))
          return {__head.right, false, nullptr};
      } else if (after(__key(h), k)) {
        if (h == __head.left)
          return {h, true, nullptr};
        __tree_base* p = __tree_prev(h);
        if (before(__key(p), k)) {
          if (!p->right)
            return {p, false, nullptr};
          return {h, true, nullptr};
        }
      } else if constexpr (Multi) {
        return __locate(k, true);
      }
    }
    return __locate(k);
  }
  iterator __attach(Node* n, __spot s) noexcept {
    __tree_link(n, s.p, s.left, __head);
    ++__count;
    return iterator(n);
  }
  auto __result(iterator it, bool inserted) noexcept {
    if constexpr (Multi)
      return it;
    else
      return pair<iterator, bool>(it, inserted);
  }
  using __inserted = conditional_t<Multi, iterator, pair<iterator, bool>>;

  // Inserts a value whose key is k, unless a unique key is already there.
  template<class K, class... A>
  __inserted __insert_key(const K& k, A&&... a) {
    __spot s = __locate(k);
    if (s.found)
      return __result(iterator(s.found), false);
    return __result(__attach(__create(static_cast<A&&>(a)...), s), true);
  }
  template<class K, class... A>
  iterator __insert_key_hint(const_iterator hint, const K& k, A&&... a) {
    __spot s = __locate_hint(hint, k);
    if (s.found)
      return iterator(s.found);
    return __attach(__create(static_cast<A&&>(a)...), s);
  }

  // Appends copies (or moves) of o's elements in the same tree shape.
  template<bool Move>
  __tree_base* __clone(__tree_base* from, __tree_base* parent) {
    Node* n;
    if constexpr (Move)
      n = __create(__ac::move(__node(from)->value));
    else
      n = __create(static_cast<const Value&>(__node(from)->value));
    n->parent = parent;
    n->red = from->red;
    n->left = n->right = nullptr;
    __AC_TRY {
      if (from->left)
        n->left = __clone<Move>(from->left, n);
      if (from->right)
        n->right = __clone<Move>(from->right, n);
    } __AC_CATCH_ALL {
      __drop_subtree(n);
      __AC_RETHROW;
    }
    return n;
  }
  template<bool Move>
  void __copy_from(const __tree& o) {
    if (!o.__count)
      return;
    __head.parent = __clone<Move>(o.__head.parent, &__head);
    __tree_base* n = __head.parent;
    while (n->left)
      n = n->left;
    __head.left = n;
    for (n = __head.parent; n->right;)
      n = n->right;
    __head.right = n;
    __count = o.__count;
  }
  // Takes over o's nodes; this must be empty.
  void __steal(__tree& o) noexcept {
    if (!o.__count)
      return;
    __head = o.__head;
    __head.parent->parent = &__head;
    __count = o.__count;
    o.__reset();
  }

  explicit __tree(const Compare& c, const Alloc& a)
      : __na(0, NodeAlloc(a)), __cmp(0, c) {
    __reset();
  }
  __tree(const __tree& o)
      : __tree(o, Alloc(Traits::select_on_container_copy_construction(o.__alloc()))) {}
  __tree(const __tree& o, const Alloc& a) : __tree(o.__comp(), a) {
    __copy_from<false>(o);
  }
  __tree(__tree&& o) noexcept(is_nothrow_move_constructible_v<Compare>)
      : __na(0, __ac::move(o.__alloc())), __cmp(0, o.__comp()) {
    __reset();
    __steal(o);
  }
  __tree(__tree&& o, const Alloc& a) : __tree(o.__comp(), a) {
    if (__alloc() == o.__alloc())
      __steal(o);
    else
      __copy_from<true>(o);
  }
  ~__tree() { __drop_subtree(__head.parent); }

  __tree& operator=(const __tree& o) {
    if (this != &o) {
      clear();
      if constexpr (Traits::propagate_on_container_copy_assignment::value)
        __alloc() = o.__alloc();
      __comp() = o.__comp();
      __copy_from<false>(o);
    }
    return *this;
  }
  __tree& operator=(__tree&& o) noexcept(Traits::is_always_equal::value &&
                                        is_nothrow_move_assignable_v<Compare>) {
    if (this != &o) {
      clear();
      __comp() = __ac::move(o.__comp());
      if constexpr (Traits::propagate_on_container_move_assignment::value) {
        __alloc() = __ac::move(o.__alloc());
        __steal(o);
      } else if (__alloc() == o.__alloc()) {
        __steal(o);
      } else {
        __copy_from<true>(o);
      }
    }
    return *this;
  }

public:
  allocator_type get_allocator() const noexcept { return allocator_type(__alloc()); }
  key_compare key_comp() const { return __comp(); }

  iterator begin() noexcept { return iterator(__head.left); }
  const_iterator begin() const noexcept { return const_iterator(__head.left); }
  iterator end() noexcept { return iterator(&__head); }
  const_iterator end() const noexcept { return const_iterator(&__head); }
  const_iterator cbegin() const noexcept { return begin(); }
  const_iterator cend() const noexcept { return end(); }
  reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
  const_reverse_iterator crbegin() const noexcept { return rbegin(); }
  const_reverse_iterator crend() const noexcept { return rend(); }

  bool empty() const noexcept { return !__count; }
  size_type size() const noexcept { return __count; }
  size_type max_size() const noexcept { return Traits::max_size(__alloc()); }

  void clear() noexcept {
    __drop_subtree(__head.parent);
    __reset();
  }

  __inserted insert(const value_type& v) { return __insert_key(KeyOf::get(v), v); }
  __inserted insert(value_type&& v) { return __insert_key(KeyOf::get(v), __ac::move(v)); }
  iterator insert(const_iterator hint, const value_type& v) {
    return __insert_key_hint(hint, KeyOf::get(v), v);
  }
  iterator insert(const_iterator hint, value_type&& v) {
    return __insert_key_hint(hint, KeyOf::get(v), __ac::move(v));
  }
  template<class I> void insert(I first, I last) {
    for (; first != last; ++first)
      emplace_hint(end(), *first);
  }
  void insert(initializer_list<value_type> l) { insert(l.begin(), l.end()); }

  template<class... A>
  __inserted emplace(A&&... a) {
    Node* n = __create(static_cast<A&&>(a)...);
    __spot s;
    __AC_TRY {
      s = __locate(__key(n));
    } __AC_CATCH_ALL {
      __drop(n);
      __AC_RETHROW;
    }
    if (s.found) {
      __drop(n);
      return __result(iterator(s.found), false);
    }
    return __result(__attach(n, s), true);
  }
  template<class... A>
  iterator emplace_hint(const_iterator hint, A&&... a) {
    Node* n = __create(static_cast<A&&>(a)...);
    __spot s;
    __AC_TRY {
      s = __locate_hint(hint, __key(n));
    } __AC_CATCH_ALL {
      __drop(n);
      __AC_RETHROW;
    }
    if (s.found) {
      __drop(n);
      return iterator(s.found);
    }
    return __attach(n, s);
  }

  iterator erase(const_iterator pos) noexcept {
    __tree_base* n = pos.__n;
    __tree_base* next = __tree_next(n);
    __tree_unlink(n, __head);
    __drop(__node(n));
    --__count;
    return iterator(next);
  }
  template<bool S = __is_set, enable_if_t<!S, int> = 0>
  iterator erase(iterator pos) noexcept { return erase(const_iterator(pos)); }
  iterator erase(const_iterator first, const_iterator last) noexcept {
    if (first == begin() && last == end()) {
      clear();
      return end();
    }
    while (first != last)
      first = erase(first);
    return iterator(last.__n);
  }
  size_type erase(const key_type& k) {
    auto range = equal_range(k);
    size_type before = __count;
    erase(range.first, range.second);
    return before - __count;
  }

  node_type extract(const_iterator pos) noexcept {
    __tree_unlink(pos.__n, __head);
    --__count;
    return node_type(__node(pos.__n), __alloc());
  }
  node_type extract(const key_type& k) {
    iterator it = find(k);
    return it == end() ? node_type() : extract(const_iterator(it));
  }
  conditional_t<Multi, iterator, __insert_return<iterator, node_type>>
  insert(node_type&& h) {
    if constexpr (Multi) {
      if (!h)
        return end();
      iterator it = __attach(h.__get(), __locate(__key(h.__get())));
      h.__release();
      return it;
    } else {
      if (!h)
        return {end(), false, node_type()};
      __spot s = __locate(__key(h.__get()));
      if (s.found)
        return {iterator(s.found), false, __ac::move(h)};
      iterator it = __attach(h.__get(), s);
      h.__release();
      return {it, true, node_type()};
    }
  }
  iterator insert(const_iterator hint, node_type&& h) {
    if (!h)
      return end();
    __spot s = __locate_hint(hint, __key(h.__get()));
    if (s.found)
      return iterator(s.found);
    iterator it = __attach(h.__get(), s);
    h.__release();
    return it;
  }
  // Moves over the nodes of a tree with the same element and allocator types.
  template<class C2, bool M2>
  void merge(__tree<Value, Key, KeyOf, C2, Alloc, M2>& o) {
    for (__tree_base* n = o.__head.left; n != &o.__head;) {
      __tree_base* next = __tree_next(n);
      __spot s = __locate(__key(n));
      if (!s.found) {
        __tree_unlink(n, o.__head);
        --o.__count;
        __attach(__node(n), s);
      }
      n = next;
    }
  }
  template<class C2, bool M2>
  void merge(__tree<Value, Key, KeyOf, C2, Alloc, M2>&& o) { merge(o); }

  void swap(__tree& o) noexcept(Traits::is_always_equal::value &&
                               is_nothrow_swappable_v<Compare>) {
    using __ac::swap;
    if constexpr (Traits::propagate_on_container_swap::value)
      swap(__alloc(), o.__alloc());
    swap(__comp(), o.__comp());
    swap(__head, o.__head);
    swap(__count, o.__count);
    __tree* both[2] = {this, &o};
    for (__tree* t : both) {
      if (t->__head.parent)
        t->__head.parent->parent = &t->__head;
      else
        t->__head.left = t->__head.right = &t->__head;
    }
  }

private:
  template<class K> __tree_base* __lower(const K& k) const {
    __tree_base* r = const_cast<__tree_base*>(&__head);
    for (__tree_base* n = __head.parent; n;) {
      if (!__comp()(__key(n), k)) {
        r = n;
        n = n->left;
      } else {
        n = n->right;
      }
    }
    return r;
  }
  template<class K> __tree_base* __upper(const K& k) const {
    __tree_base* r = const_cast<__tree_base*>(&__head);
    for (__tree_base* n = __head.parent; n;) {
      if (__comp()(k, __key(n))) {
        r = n;
        n = n->left;
      } else {
        n = n->right;
      }
    }
    return r;
  }
  template<class K> __tree_base* __find(const K& k) const {
    __tree_base* n = __lower(k);
    if (n != &__head && __comp()(k, __key(n)))
      return const_cast<__tree_base*>(&__head);
    return n;
  }
  template<class K> size_type __count_of(const K& k) const {
    size_type c = 0;
    for (__tree_base* n = __lower(k); n != &__head && !__comp()(k, __key(n));
         n = __tree_next(n))
      c++;
    return c;
  }
  template<class C> using __if_transparent = enable_if_t<__transparent<C>, int>;

public:
#define __AC_LOOKUP(name, result, expr)                                             \
  result name(const key_type& k) { return expr; }                                   \
  template<class K, class C = Compare, __if_transparent<C> = 0>                     \
  result name(const K& k) { return expr; }
  __AC_LOOKUP(find, iterator, iterator(__find(k)))
  __AC_LOOKUP(lower_bound, iterator, iterator(__lower(k)))
  __AC_LOOKUP(upper_bound, iterator, iterator(__upper(k)))
#undef __AC_LOOKUP
#define __AC_LOOKUP(name, result, expr)                                             \
  result name(const key_type& k) const { return expr; }                             \
  template<class K, class C = Compare, __if_transparent<C> = 0>                     \
  result name(const K& k) const { return expr; }
  __AC_LOOKUP(find, const_iterator, const_iterator(__find(k)))
  __AC_LOOKUP(lower_bound, const_iterator, const_iterator(__lower(k)))
  __AC_LOOKUP(upper_bound, const_iterator, const_iterator(__upper(k)))
  __AC_LOOKUP(count, size_type, __count_of(k))
  __AC_LOOKUP(contains, bool, __find(k) != &__head)
#undef __AC_LOOKUP
  pair<iterator, iterator> equal_range(const key_type& k) {
    return {lower_bound(k), upper_bound(k)};
  }
  pair<const_iterator, const_iterator> equal_range(const key_type& k) const {
    return {lower_bound(k), upper_bound(k)};
  }
  template<class K, class C = Compare, __if_transparent<C> = 0>
  pair<iterator, iterator> equal_range(const K& k) {
    return {lower_bound(k), upper_bound(k)};
  }
  template<class K, class C = Compare, __if_transparent<C> = 0>
  pair<const_iterator, const_iterator> equal_range(const K& k) const {
    return {lower_bound(k), upper_bound(k)};
  }

  template<class, class, class, class, class, bool> friend class __tree;
};

}
__AC_END

#endif
