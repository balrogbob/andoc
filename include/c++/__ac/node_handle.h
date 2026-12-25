// What the associative containers share: key extraction and node handles.
#ifndef _AC_NODE_HANDLE_H
#define _AC_NODE_HANDLE_H

#include <__ac/alloc.h>
#include <__ac/move.h>
#include <__ac/pair.h>

__AC_BEGIN
namespace __detail {

struct __key_self {
  template<class V> static constexpr const V& get(const V& v) noexcept { return v; }
};
struct __key_first {
  template<class P> static constexpr auto& get(const P& p) noexcept { return p.first; }
};

template<class C, class = void> inline constexpr bool __transparent = false;
template<class C>
inline constexpr bool __transparent<C, void_t<typename C::is_transparent>> = true;

// Owns one node taken out of a container. Node has a member `value`.
template<class Node, class NodeAlloc, class KeyOf>
class __node_handle {
  using Traits = allocator_traits<NodeAlloc>;
  using Value = decltype(Node::value);
  Node* __node = nullptr;
  union {
    NodeAlloc __alloc;
  };

  void __destroy() noexcept {
    if (__node) {
      Traits::destroy(__alloc, __builtin_addressof(__node->value));
      Traits::deallocate(__alloc, __node, 1);
      __alloc.~NodeAlloc();
      __node = nullptr;
    }
  }
  void __take(__node_handle& o) noexcept {
    if (o.__node) {
      ::new (static_cast<void*>(__builtin_addressof(__alloc)))
          NodeAlloc(static_cast<NodeAlloc&&>(o.__alloc));
      __node = o.__node;
      o.__alloc.~NodeAlloc();
      o.__node = nullptr;
    }
  }

public:
  using allocator_type = typename Traits::template rebind_alloc<Value>;

  __node_handle() noexcept {}
  __node_handle(Node* n, const NodeAlloc& a) noexcept : __node(n) {
    ::new (static_cast<void*>(__builtin_addressof(__alloc))) NodeAlloc(a);
  }
  __node_handle(__node_handle&& o) noexcept { __take(o); }
  __node_handle& operator=(__node_handle&& o) noexcept {
    if (this != &o) {
      __destroy();
      __take(o);
    }
    return *this;
  }
  ~__node_handle() { __destroy(); }

  bool empty() const noexcept { return !__node; }
  explicit operator bool() const noexcept { return __node != nullptr; }
  allocator_type get_allocator() const { return allocator_type(__alloc); }
  Value& value() const { return __node->value; }
  auto& key() const {
    using K = remove_cvref_t<decltype(KeyOf::get(__node->value))>;
    return const_cast<K&>(KeyOf::get(__node->value));
  }
  auto& mapped() const { return __node->value.second; }
  void swap(__node_handle& o) noexcept {
    __node_handle t(static_cast<__node_handle&&>(o));
    o.__take(*this);
    __take(t);
  }
  friend void swap(__node_handle& a, __node_handle& b) noexcept { a.swap(b); }

  Node* __get() const noexcept { return __node; }
  // The container has taken the node back.
  void __release() noexcept {
    if (__node) {
      __alloc.~NodeAlloc();
      __node = nullptr;
    }
  }
};

template<class Iterator, class NodeHandle>
struct __insert_return {
  Iterator position;
  bool inserted;
  NodeHandle node;
};

}
__AC_END

#endif
