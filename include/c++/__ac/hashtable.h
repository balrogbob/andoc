// The hash table under the unordered containers.
//
// All elements are in one singly linked list, those of a bucket next to each
// other; a bucket points to the link before its first element. Every node
// keeps its hash, so that lookups skip other keys without comparing and
// rehashing calls nothing that could throw. Equivalent keys are adjacent.
#ifndef _AC_HASHTABLE_H
#define _AC_HASHTABLE_H

#include <__ac/algo_base.h>
#include <__ac/ebo.h>
#include <__ac/hash.h>
#include <__ac/iterator_base.h>
#include <__ac/node_handle.h>
#include <__ac/operators.h>
#include <initializer_list>
#include <new>

__AC_BEGIN
namespace __detail {

struct __hash_link {
  __hash_link* next;
};
template<class V>
struct __hash_node : __hash_link {
  size_t hash;
  union {
    V value;
  };
  __hash_node() {}
  ~__hash_node() {}
};

// Spreads the hash over a table of 2^(64-shift) buckets.
inline size_t __bucket_of(size_t h, unsigned shift) noexcept {
  return static_cast<size_t>((h * 0x9E3779B97F4A7C15ull) >> shift);
}

template<class V, bool Const>
struct __hash_iter {
  using iterator_category = forward_iterator_tag;
  using value_type = V;
  using difference_type = ptrdiff_t;
  using pointer = conditional_t<Const, const V*, V*>;
  using reference = conditional_t<Const, const V&, V&>;

  __hash_node<V>* __n;

  __hash_iter() noexcept : __n(nullptr) {}
  explicit __hash_iter(__hash_link* n) noexcept : __n(static_cast<__hash_node<V>*>(n)) {}
  template<bool C, enable_if_t<Const && !C, int> = 0>
  __hash_iter(__hash_iter<V, C> o) noexcept : __n(o.__n) {}

  reference operator*() const noexcept { return __n->value; }
  pointer operator->() const noexcept { return __builtin_addressof(__n->value); }
  __hash_iter& operator++() noexcept {
    __n = static_cast<__hash_node<V>*>(__n->next);
    return *this;
  }
  __hash_iter operator++(int) noexcept {
    __hash_iter t = *this;
    ++*this;
    return t;
  }
  friend bool operator==(__hash_iter a, __hash_iter b) noexcept { return a.__n == b.__n; }
  friend bool operator!=(__hash_iter a, __hash_iter b) noexcept { return a.__n != b.__n; }
};

// Walks one bucket.
template<class V, bool Const>
struct __hash_local_iter : __hash_iter<V, Const> {
  size_t __bucket = 0;
  unsigned __shift = 0;

  __hash_local_iter() noexcept = default;
  __hash_local_iter(__hash_link* n, size_t bucket, unsigned shift) noexcept
      : __hash_iter<V, Const>(n), __bucket(bucket), __shift(shift) {}
  template<bool C, enable_if_t<Const && !C, int> = 0>
  __hash_local_iter(__hash_local_iter<V, C> o) noexcept
      : __hash_iter<V, Const>(o.__n), __bucket(o.__bucket), __shift(o.__shift) {}

  __hash_local_iter& operator++() noexcept {
    __hash_iter<V, Const>::operator++();
    if (this->__n && __bucket_of(this->__n->hash, __shift) != __bucket)
      this->__n = nullptr;
    return *this;
  }
  __hash_local_iter operator++(int) noexcept {
    __hash_local_iter t = *this;
    ++*this;
    return t;
  }
};

template<class Value, class Key, class KeyOf, class Hash, class Eq, class Alloc, bool Multi>
class __hashtable {
protected:
  using Node = __hash_node<Value>;
  using NodeAlloc = typename allocator_traits<Alloc>::template rebind_alloc<Node>;
  using Traits = allocator_traits<NodeAlloc>;
  using BucketAlloc = typename allocator_traits<Alloc>::template rebind_alloc<__hash_link*>;
  static constexpr bool __is_set = is_same_v<KeyOf, __key_self>;

public:
  using key_type = Key;
  using value_type = Value;
  using hasher = Hash;
  using key_equal = Eq;
  using allocator_type = Alloc;
  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using reference = Value&;
  using const_reference = const Value&;
  using pointer = typename allocator_traits<Alloc>::pointer;
  using const_pointer = typename allocator_traits<Alloc>::const_pointer;
  using iterator = __hash_iter<Value, __is_set>;
  using const_iterator = __hash_iter<Value, true>;
  using local_iterator = __hash_local_iter<Value, __is_set>;
  using const_local_iterator = __hash_local_iter<Value, true>;
  using node_type = __node_handle<Node, NodeAlloc, KeyOf>;

protected:
  __hash_link __first{nullptr};  // before the first element
  __hash_link** __buckets = nullptr;
  size_t __nbuckets = 0;         // zero or a power of two
  unsigned __shift = 0;
  size_t __count = 0;
  float __max_load = 1.0f;
  __ebo<NodeAlloc, 0> __na;
  __ebo<Hash, 1> __h;
  __ebo<Eq, 2> __e;

  NodeAlloc& __alloc() noexcept { return __na.__get(); }
  const NodeAlloc& __alloc() const noexcept { return __na.__get(); }
  Hash& __hasher() noexcept { return __h.__get(); }
  const Hash& __hasher() const noexcept { return __h.__get(); }
  Eq& __eq() noexcept { return __e.__get(); }
  const Eq& __eq() const noexcept { return __e.__get(); }
  static Node* __node(__hash_link* n) noexcept { return static_cast<Node*>(n); }
  static const Key& __key(const __hash_link* n) noexcept {
    return KeyOf::get(static_cast<const Node*>(n)->value);
  }
  size_t __index(size_t h) const noexcept { return __bucket_of(h, __shift); }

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
  void __drop_all() noexcept {
    for (__hash_link* n = __first.next; n;) {
      __hash_link* next = n->next;
      __drop(__node(n));
      n = next;
    }
    __first.next = nullptr;
    __count = 0;
  }
  void __free_buckets() noexcept {
    if (__nbuckets) {
      BucketAlloc a(__alloc());
      allocator_traits<BucketAlloc>::deallocate(a, __buckets, __nbuckets);
      __buckets = nullptr;
      __nbuckets = 0;
    }
  }

  // Links n after `prev`, which is in n's bucket or before it.
  void __link_after(__hash_link* prev, Node* n) noexcept {
    size_t b = __index(n->hash);
    n->next = prev->next;
    prev->next = n;
    if (n->next) {
      size_t after = __index(__node(n->next)->hash);
      if (after != b)
        __buckets[after] = n;
    }
  }
  void __link_at_bucket(Node* n) noexcept {
    size_t b = __index(n->hash);
    if (__buckets[b]) {
      n->next = __buckets[b]->next;
      __buckets[b]->next = n;
    } else {
      __link_after(&__first, n);
      __buckets[b] = &__first;
    }
  }
  // Takes n, which follows prev, out of the list.
  void __unlink_after(__hash_link* prev, Node* n) noexcept {
    size_t b = __index(n->hash);
    prev->next = n->next;
    --__count;
    size_t after = n->next ? __index(__node(n->next)->hash) : 0;
    if (n->next && after != b)
      __buckets[after] = prev;
    if (__buckets[b] == prev && (!n->next || after != b))
      __buckets[b] = nullptr;
  }
  __hash_link* __before(const __hash_link* n) const noexcept {
    __hash_link* p = __buckets[__index(static_cast<const Node*>(n)->hash)];
    while (p->next != n)
      p = p->next;
    return p;
  }

  void __set_buckets(size_t n) {
    BucketAlloc a(__alloc());
    __hash_link** table = allocator_traits<BucketAlloc>::allocate(a, n);
    __builtin_memset(table, 0, n * sizeof *table);
    __free_buckets();
    __buckets = table;
    __nbuckets = n;
    __shift = 64 - __builtin_ctzll(n);
    __hash_link* node = __first.next;
    __first.next = nullptr;
    Node* last = nullptr;
    while (node) {
      __hash_link* next = node->next;
      Node* cur = __node(node);
      // A run of equal hashes stays together, in order.
      if (last && last->hash == cur->hash)
        __link_after(last, cur);
      else
        __link_at_bucket(cur);
      last = cur;
      node = next;
    }
  }
  static size_t __round_up(size_t n) noexcept {
    size_t p = 2;
    while (p < n)
      p *= 2;
    return p;
  }
  size_t __buckets_for(size_t elements) const noexcept {
    float need = static_cast<float>(elements) / __max_load;
    size_t n = static_cast<size_t>(need);
    return n + (static_cast<float>(n) < need);
  }
  // Makes room for one more element.
  void __grow() {
    if (static_cast<float>(__count + 1) > static_cast<float>(__nbuckets) * __max_load) {
      size_t n = __buckets_for(__count + 1);
      if (n < 2 * __nbuckets)
        n = 2 * __nbuckets;
      __set_buckets(__round_up(n < 8 ? 8 : n));
    }
  }

  template<class K>
  Node* __find_hashed(const K& k, size_t h) const {
    if (!__count)
      return nullptr;
    size_t b = __index(h);
    __hash_link* p = __buckets[b];
    if (!p)
      return nullptr;
    for (Node* n = __node(p->next); n; n = __node(n->next)) {
      if (n->hash == h) {
        if (__eq()(__key(n), k))
          return n;
      } else if (__index(n->hash) != b) {
        break;
      }
    }
    return nullptr;
  }
  template<class K> Node* __find(const K& k) const {
    return __count ? __find_hashed(k, __hasher()(k)) : nullptr;
  }
  // The node after the last one equivalent to n.
  __hash_link* __range_end(Node* n) const {
    __hash_link* e = n->next;
    if constexpr (Multi)
      while (e && __node(e)->hash == n->hash && __eq()(__key(e), __key(n)))
        e = e->next;
    return e;
  }

  auto __result(__hash_link* n, bool inserted) noexcept {
    if constexpr (Multi)
      return iterator(n);
    else
      return pair<iterator, bool>(iterator(n), inserted);
  }
  using __inserted = conditional_t<Multi, iterator, pair<iterator, bool>>;

  // Adds a node whose hash is set; `same` is an equivalent element or null.
  iterator __attach(Node* n, Node* same) {
    __grow();
    if (same)
      __link_after(same, n);
    else
      __link_at_bucket(n);
    ++__count;
    return iterator(n);
  }
  // Attaches a node made by the caller, or returns the element with its key;
  // the node is still the caller's then, and after an exception.
  pair<Node*, bool> __adopt(Node* n) {
    n->hash = __hasher()(__key(n));
    Node* same = __find_hashed(__key(n), n->hash);
    if (!Multi && same)
      return {same, false};
    __attach(n, same);
    return {n, true};
  }
  template<class K, class... A>
  __inserted __insert_key(const K& k, A&&... a) {
    size_t h = __hasher()(k);
    Node* same = __find_hashed(k, h);
    if (!Multi && same)
      return __result(same, false);
    Node* n = __create(static_cast<A&&>(a)...);
    n->hash = h;
    __AC_TRY {
      __attach(n, same);
    } __AC_CATCH_ALL {
      __drop(n);
      __AC_RETHROW;
    }
    return __result(n, true);
  }

  template<bool Move>
  void __copy_from(const __hashtable& o) {
    if (!o.__count)
      return;
    __set_buckets(__round_up(__buckets_for(o.__count)));
    Node* last = nullptr;
    for (__hash_link* p = o.__first.next; p; p = p->next) {
      Node* n;
      if constexpr (Move)
        n = __create(__ac::move(__node(p)->value));
      else
        n = __create(static_cast<const Value&>(__node(p)->value));
      n->hash = __node(p)->hash;
      if (last && last->hash == n->hash)
        __link_after(last, n);
      else
        __link_at_bucket(n);
      last = n;
      ++__count;
    }
  }
  // Takes over o's elements and buckets; this must be empty.
  void __steal(__hashtable& o) noexcept {
    __free_buckets();
    __first.next = o.__first.next;
    __buckets = o.__buckets;
    __nbuckets = o.__nbuckets;
    __shift = o.__shift;
    __count = o.__count;
    o.__first.next = nullptr;
    o.__buckets = nullptr;
    o.__nbuckets = 0;
    o.__count = 0;
    __fix_first();
  }
  // The first element's bucket points into the object itself.
  void __fix_first() noexcept {
    if (__first.next)
      __buckets[__index(__node(__first.next)->hash)] = &__first;
  }

  __hashtable(size_type n, const Hash& h, const Eq& e, const Alloc& a)
      : __na(0, NodeAlloc(a)), __h(0, h), __e(0, e) {
    if (n)
      __set_buckets(__round_up(n));
  }
  __hashtable(const __hashtable& o)
      : __hashtable(o, Alloc(Traits::select_on_container_copy_construction(o.__alloc()))) {}
  __hashtable(const __hashtable& o, const Alloc& a)
      : __hashtable(0, o.__hasher(), o.__eq(), a) {
    __max_load = o.__max_load;
    __copy_from<false>(o);
  }
  __hashtable(__hashtable&& o) noexcept(is_nothrow_move_constructible_v<Hash> &&
                                       is_nothrow_move_constructible_v<Eq>)
      : __max_load(o.__max_load), __na(0, __ac::move(o.__alloc())), __h(0, o.__hasher()),
        __e(0, o.__eq()) {
    __steal(o);
  }
  __hashtable(__hashtable&& o, const Alloc& a) : __hashtable(0, o.__hasher(), o.__eq(), a) {
    __max_load = o.__max_load;
    if (__alloc() == o.__alloc())
      __steal(o);
    else
      __copy_from<true>(o);
  }
  ~__hashtable() {
    __drop_all();
    __free_buckets();
  }

  __hashtable& operator=(const __hashtable& o) {
    if (this != &o) {
      __drop_all();
      __free_buckets();
      if constexpr (Traits::propagate_on_container_copy_assignment::value)
        __alloc() = o.__alloc();
      __hasher() = o.__hasher();
      __eq() = o.__eq();
      __max_load = o.__max_load;
      __copy_from<false>(o);
    }
    return *this;
  }
  __hashtable& operator=(__hashtable&& o) noexcept(Traits::is_always_equal::value &&
                                                  is_nothrow_move_assignable_v<Hash> &&
                                                  is_nothrow_move_assignable_v<Eq>) {
    if (this != &o) {
      __drop_all();
      __free_buckets();
      __hasher() = __ac::move(o.__hasher());
      __eq() = __ac::move(o.__eq());
      __max_load = o.__max_load;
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
  hasher hash_function() const { return __hasher(); }
  key_equal key_eq() const { return __eq(); }

  iterator begin() noexcept { return iterator(__first.next); }
  const_iterator begin() const noexcept { return const_iterator(__first.next); }
  iterator end() noexcept { return iterator(); }
  const_iterator end() const noexcept { return const_iterator(); }
  const_iterator cbegin() const noexcept { return begin(); }
  const_iterator cend() const noexcept { return end(); }

  bool empty() const noexcept { return !__count; }
  size_type size() const noexcept { return __count; }
  size_type max_size() const noexcept { return Traits::max_size(__alloc()); }

  void clear() noexcept {
    __drop_all();
    if (__nbuckets)
      __builtin_memset(__buckets, 0, __nbuckets * sizeof *__buckets);
  }

  __inserted insert(const value_type& v) { return __insert_key(KeyOf::get(v), v); }
  __inserted insert(value_type&& v) { return __insert_key(KeyOf::get(v), __ac::move(v)); }
  iterator insert(const_iterator, const value_type& v) { return __iter(insert(v)); }
  iterator insert(const_iterator, value_type&& v) { return __iter(insert(__ac::move(v))); }
  template<class I> void insert(I first, I last) {
    for (; first != last; ++first)
      emplace(*first);
  }
  void insert(initializer_list<value_type> l) { insert(l.begin(), l.end()); }

  template<class... A>
  __inserted emplace(A&&... a) {
    Node* n = __create(static_cast<A&&>(a)...);
    pair<Node*, bool> r;
    __AC_TRY {
      r = __adopt(n);
    } __AC_CATCH_ALL {
      __drop(n);
      __AC_RETHROW;
    }
    if (!r.second)
      __drop(n);
    return __result(r.first, r.second);
  }
  template<class... A>
  iterator emplace_hint(const_iterator, A&&... a) {
    return __iter(emplace(static_cast<A&&>(a)...));
  }

  iterator erase(const_iterator pos) noexcept {
    Node* n = pos.__n;
    __hash_link* next = n->next;
    __unlink_after(__before(n), n);
    __drop(n);
    return iterator(next);
  }
  template<bool S = __is_set, enable_if_t<!S, int> = 0>
  iterator erase(iterator pos) noexcept { return erase(const_iterator(pos)); }
  iterator erase(const_iterator first, const_iterator last) noexcept {
    while (first != last)
      first = erase(first);
    return iterator(last.__n);
  }
  size_type erase(const key_type& k) {
    Node* n = __find(k);
    if (!n)
      return 0;
    __hash_link* stop = __range_end(n);
    __hash_link* prev = __before(n);
    // k may be a reference into an element, so find the range first.
    size_type removed = 0;
    while (prev->next != stop) {
      Node* victim = __node(prev->next);
      __unlink_after(prev, victim);
      __drop(victim);
      removed++;
    }
    return removed;
  }

  node_type extract(const_iterator pos) noexcept {
    Node* n = pos.__n;
    __unlink_after(__before(n), n);
    return node_type(n, __alloc());
  }
  node_type extract(const key_type& k) {
    Node* n = __find(k);
    return n ? extract(const_iterator(n)) : node_type();
  }
  conditional_t<Multi, iterator, __insert_return<iterator, node_type>>
  insert(node_type&& nh) {
    if constexpr (Multi) {
      if (!nh)
        return end();
      iterator it(__adopt(nh.__get()).first);
      nh.__release();
      return it;
    } else {
      if (!nh)
        return {end(), false, node_type()};
      pair<Node*, bool> r = __adopt(nh.__get());
      if (!r.second)
        return {iterator(r.first), false, __ac::move(nh)};
      nh.__release();
      return {iterator(r.first), true, node_type()};
    }
  }
  iterator insert(const_iterator, node_type&& nh) {
    if (!nh)
      return end();
    pair<Node*, bool> r = __adopt(nh.__get());
    if (r.second)
      nh.__release();
    return iterator(r.first);
  }
  // Moves over the nodes of a table with the same element and allocator types.
  template<class H2, class E2, bool M2>
  void merge(__hashtable<Value, Key, KeyOf, H2, E2, Alloc, M2>& o) {
    for (__hash_link* p = o.__first.next; p;) {
      Node* n = __node(p);
      p = p->next;
      size_t h = __hasher()(__key(n));
      Node* same = __find_hashed(__key(n), h);
      if (!Multi && same)
        continue;
      __grow();
      o.__unlink_after(o.__before(n), n);
      n->hash = h;
      __attach(n, same);
    }
  }
  template<class H2, class E2, bool M2>
  void merge(__hashtable<Value, Key, KeyOf, H2, E2, Alloc, M2>&& o) { merge(o); }

  void swap(__hashtable& o) noexcept(Traits::is_always_equal::value &&
                                    is_nothrow_swappable_v<Hash> &&
                                    is_nothrow_swappable_v<Eq>) {
    using __ac::swap;
    if constexpr (Traits::propagate_on_container_swap::value)
      swap(__alloc(), o.__alloc());
    swap(__hasher(), o.__hasher());
    swap(__eq(), o.__eq());
    swap(__first.next, o.__first.next);
    swap(__buckets, o.__buckets);
    swap(__nbuckets, o.__nbuckets);
    swap(__shift, o.__shift);
    swap(__count, o.__count);
    swap(__max_load, o.__max_load);
    __fix_first();
    o.__fix_first();
  }

  iterator find(const key_type& k) { return iterator(__find(k)); }
  const_iterator find(const key_type& k) const { return const_iterator(__find(k)); }
  bool contains(const key_type& k) const { return __find(k) != nullptr; }
  size_type count(const key_type& k) const {
    Node* n = __find(k);
    if (!n)
      return 0;
    size_type c = 0;
    for (__hash_link *p = n, *stop = __range_end(n); p != stop; p = p->next)
      c++;
    return c;
  }
  pair<iterator, iterator> equal_range(const key_type& k) {
    Node* n = __find(k);
    return {iterator(n), iterator(n ? __range_end(n) : nullptr)};
  }
  pair<const_iterator, const_iterator> equal_range(const key_type& k) const {
    Node* n = __find(k);
    return {const_iterator(n), const_iterator(n ? __range_end(n) : nullptr)};
  }

  size_type bucket_count() const noexcept { return __nbuckets; }
  size_type max_bucket_count() const noexcept { return max_size(); }
  size_type bucket(const key_type& k) const { return __index(__hasher()(k)); }
  local_iterator begin(size_type b) noexcept {
    return local_iterator(__buckets[b] ? __buckets[b]->next : nullptr, b, __shift);
  }
  const_local_iterator begin(size_type b) const noexcept {
    return const_local_iterator(__buckets[b] ? __buckets[b]->next : nullptr, b, __shift);
  }
  local_iterator end(size_type b) noexcept { return local_iterator(nullptr, b, __shift); }
  const_local_iterator end(size_type b) const noexcept {
    return const_local_iterator(nullptr, b, __shift);
  }
  const_local_iterator cbegin(size_type b) const noexcept { return begin(b); }
  const_local_iterator cend(size_type b) const noexcept { return end(b); }
  size_type bucket_size(size_type b) const noexcept {
    size_type n = 0;
    for (const_local_iterator i = begin(b), e = end(b); i != e; ++i)
      n++;
    return n;
  }

  float load_factor() const noexcept {
    return __nbuckets ? static_cast<float>(__count) / static_cast<float>(__nbuckets) : 0.0f;
  }
  float max_load_factor() const noexcept { return __max_load; }
  void max_load_factor(float f) { __max_load = f; }
  void rehash(size_type n) {
    size_t need = __buckets_for(__count);
    if (n < need)
      n = need;
    if (n)
      n = __round_up(n);
    if (n != __nbuckets) {
      if (n)
        __set_buckets(n);
      else
        __free_buckets();
    }
  }
  void reserve(size_type n) { rehash(__buckets_for(n)); }

  // Same elements, in any order.
  bool __equals(const __hashtable& o) const {
    if (__count != o.__count)
      return false;
    for (__hash_link* p = __first.next; p;) {
      Node* n = __node(p);
      if constexpr (Multi) {
        Node* m = o.__find(__key(n));
        if (!m)
          return false;
        __hash_link* mine = __range_end(n);
        __hash_link* theirs = o.__range_end(m);
        // Each value occurs as often on both sides.
        size_t a = 0, b = 0;
        for (__hash_link* i = n; i != mine; i = i->next)
          a++;
        for (__hash_link* i = m; i != theirs; i = i->next)
          b++;
        if (a != b)
          return false;
        for (__hash_link* i = n; i != mine; i = i->next) {
          size_t here = 0, there = 0;
          for (__hash_link* j = n; j != mine; j = j->next)
            here += __node(j)->value == __node(i)->value;
          for (__hash_link* j = m; j != theirs; j = j->next)
            there += __node(j)->value == __node(i)->value;
          if (here != there)
            return false;
        }
        p = mine;
      } else {
        Node* m = o.__find(__key(n));
        if (!m || !(m->value == n->value))
          return false;
        p = p->next;
      }
    }
    return true;
  }

private:
  static iterator __iter(iterator it) noexcept { return it; }
  static iterator __iter(const pair<iterator, bool>& r) noexcept { return r.first; }

  template<class, class, class, class, class, class, bool> friend class __hashtable;
};

}
__AC_END

#endif
