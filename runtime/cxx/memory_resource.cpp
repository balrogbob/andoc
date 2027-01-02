// The compiled part of <memory_resource>.
#include <memory_resource>

namespace std { inline namespace __ac { namespace pmr {

memory_resource::~memory_resource() {}

namespace {
struct NewDelete final : memory_resource {
  void* do_allocate(size_t n, size_t align) override {
    return align > __STDCPP_DEFAULT_NEW_ALIGNMENT__ ? ::operator new(n, align_val_t(align)) : ::operator new(n);
  }
  void do_deallocate(void* p, size_t, size_t align) override {
    if (align > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
      ::operator delete(p, align_val_t(align));
    else
      ::operator delete(p);
  }
  bool do_is_equal(const memory_resource& o) const noexcept override { return this == &o; }
};
struct Null final : memory_resource {
  void* do_allocate(size_t, size_t) override { __throw_bad_alloc(); }
  void do_deallocate(void*, size_t, size_t) override {}
  bool do_is_equal(const memory_resource& o) const noexcept override { return this == &o; }
};
// Never destroyed: objects that are may still use them.
template<class T> memory_resource* only() {
  alignas(T) static unsigned char room[sizeof(T)];
  static memory_resource* r = ::new (static_cast<void*>(room)) T;
  return r;
}
memory_resource* default_resource;
}

memory_resource* new_delete_resource() noexcept { return only<NewDelete>(); }
memory_resource* null_memory_resource() noexcept { return only<Null>(); }
memory_resource* get_default_resource() noexcept {
  memory_resource* r = __atomic_load_n(&default_resource, __ATOMIC_ACQUIRE);
  return r ? r : new_delete_resource();
}
memory_resource* set_default_resource(memory_resource* r) noexcept {
  memory_resource* old = __atomic_exchange_n(&default_resource, r, __ATOMIC_ACQ_REL);
  return old ? old : new_delete_resource();
}

monotonic_buffer_resource::~monotonic_buffer_resource() { release(); }
void* monotonic_buffer_resource::do_allocate(size_t n, size_t align) {
  if (!n)
    n = 1;
  size_t pad = -reinterpret_cast<uintptr_t>(__at) & (align - 1);
  if (!__at || __left < pad || __left - pad < n) {
    constexpr size_t head = (sizeof(Chunk) + alignof(max_align_t) - 1) / alignof(max_align_t) * alignof(max_align_t);
    size_t slack = head + (align > alignof(max_align_t) ? align : 0);
    if (n > size_t(-1) / 2 - slack)
      __throw_bad_alloc();
    size_t size = (n > __next_size ? n : __next_size) + slack;
    char* p = static_cast<char*>(__up->allocate(size, alignof(max_align_t)));
    __chunks = ::new (static_cast<void*>(p)) Chunk{__chunks, size};
    __at = p + head;
    __left = size - head;
    if (__next_size < size_t(-1) / 4)
      __next_size *= 2;
    pad = -reinterpret_cast<uintptr_t>(__at) & (align - 1);
  }
  char* r = __at + pad;
  __at = r + n;
  __left -= pad + n;
  return r;
}
void monotonic_buffer_resource::release() {
  while (Chunk* c = __chunks) {
    __chunks = c->next;
    __up->deallocate(c, c->size, alignof(max_align_t));
  }
  __at = __first;
  __left = __first_size;
  __next_size = __start_size;
}

// The pools have blocks of 8, 16, 32, ... bytes, each aligned to its size up to
// what the chunks are aligned to. Larger ones come from upstream, with a chunk's
// header behind them.
namespace {
int pool_of(size_t n) {
  int k = 0;
  while ((size_t(8) << k) < n)
    k++;
  return k;
}
constexpr size_t chunk_align = 64;
size_t header_at(size_t n, size_t align) { return (n + align - 1) / align * align; }
}

unsynchronized_pool_resource::unsynchronized_pool_resource(const pool_options& o, memory_resource* up) : __up(up), __o(o) {
  constexpr size_t most = size_t(8) << (__max_pools - 1);
  size_t n = o.largest_required_pool_block;
  __o.largest_required_pool_block = size_t(8) << pool_of(!n ? 4096 : n > most ? most : n);
  if (!__o.max_blocks_per_chunk || __o.max_blocks_per_chunk > 1 << 16)
    __o.max_blocks_per_chunk = 1 << 16;
}
unsynchronized_pool_resource::~unsynchronized_pool_resource() { release(); }
void unsynchronized_pool_resource::__refill(int k) {
  size_t block = size_t(8) << k, n = __blocks[k] ? __blocks[k] : block < 1024 ? 1024 / block : 1;
  if (n > __o.max_blocks_per_chunk)
    n = __o.max_blocks_per_chunk;
  size_t align = block > chunk_align ? block : chunk_align;
  size_t at = header_at(n * block, alignof(Chunk)), size = at + sizeof(Chunk);
  char* p = static_cast<char*>(__up->allocate(size, align));
  __chunks = ::new (static_cast<void*>(p + at)) Chunk{__chunks, nullptr, size, align};
  for (size_t i = n; i-- > 0;)
    __free[k] = ::new (static_cast<void*>(p + i * block)) Free{__free[k]};
  __blocks[k] = n * 2;
}
void* unsynchronized_pool_resource::do_allocate(size_t n, size_t align) {
  size_t need = n > align ? n : align;
  if (need <= __o.largest_required_pool_block) {
    int k = pool_of(need);
    if (!__free[k])
      __refill(k);
    Free* f = __free[k];
    __free[k] = f->next;
    return f;
  }
  if (n > size_t(-1) / 2)
    __throw_bad_alloc();
  if (align < alignof(Chunk))
    align = alignof(Chunk);
  size_t at = header_at(n, alignof(Chunk)), size = at + sizeof(Chunk);
  char* p = static_cast<char*>(__up->allocate(size, align));
  Chunk* c = ::new (static_cast<void*>(p + at)) Chunk{__large, nullptr, size, align};
  if (__large)
    __large->prev = c;
  __large = c;
  return p;
}
void unsynchronized_pool_resource::do_deallocate(void* p, size_t n, size_t align) {
  size_t need = n > align ? n : align;
  if (need <= __o.largest_required_pool_block) {
    int k = pool_of(need);
    __free[k] = ::new (p) Free{__free[k]};
    return;
  }
  Chunk* c = reinterpret_cast<Chunk*>(static_cast<char*>(p) + header_at(n, alignof(Chunk)));
  if (c->prev)
    c->prev->next = c->next;
  else
    __large = c->next;
  if (c->next)
    c->next->prev = c->prev;
  __up->deallocate(p, c->size, c->align);
}
void unsynchronized_pool_resource::release() {
  for (Chunk** list : {&__chunks, &__large}) {
    while (Chunk* c = *list) {
      *list = c->next;
      size_t size = c->size, align = c->align;
      __up->deallocate(reinterpret_cast<char*>(c) - (size - sizeof(Chunk)), size, align);
    }
  }
  for (Free*& f : __free)
    f = nullptr;
}

synchronized_pool_resource::~synchronized_pool_resource() {}
void* synchronized_pool_resource::do_allocate(size_t n, size_t align) {
  lock_guard<mutex> l(__m);
  return __pool.allocate(n, align);
}
void synchronized_pool_resource::do_deallocate(void* p, size_t n, size_t align) {
  lock_guard<mutex> l(__m);
  __pool.deallocate(p, n, align);
}
void synchronized_pool_resource::release() {
  lock_guard<mutex> l(__m);
  __pool.release();
}

}}}
