// The exception_ptr functions of the ABI runtime, on libsupc++, which lacks
// them. Compiled against the system headers; only until the runtime is there.
#include <cstring>
#include <exception>
#include <new>

namespace {
// An exception_ptr that does not own its reference.
struct Borrowed {
  std::exception_ptr p;
  explicit Borrowed(void* obj) { std::memcpy(static_cast<void*>(&p), &obj, sizeof obj); }
  ~Borrowed() { std::memset(static_cast<void*>(&p), 0, sizeof p); }
};
// Takes one more reference and returns the object.
void* keep(const std::exception_ptr& p) {
  alignas(std::exception_ptr) unsigned char buf[sizeof(std::exception_ptr)];
  ::new (buf) std::exception_ptr(p);
  void* obj;
  std::memcpy(&obj, buf, sizeof obj);
  return obj;
}
}

extern "C" {
void* __cxa_current_primary_exception() noexcept { return keep(std::current_exception()); }
void __cxa_increment_exception_refcount(void* obj) noexcept {
  if (obj)
    keep(Borrowed(obj).p);
}
void __cxa_decrement_exception_refcount(void* obj) noexcept {
  if (!obj)
    return;
  alignas(std::exception_ptr) unsigned char buf[sizeof(std::exception_ptr)];
  std::memcpy(buf, &obj, sizeof obj);
  reinterpret_cast<std::exception_ptr*>(buf)->~exception_ptr();
}
void __cxa_rethrow_primary_exception(void* obj) {
  if (obj) {
    Borrowed b(obj);
    std::exception_ptr copy = b.p;
    std::rethrow_exception(copy);
  }
}
}
