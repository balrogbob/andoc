// The <stdexcept> classes. The message is a counted copy.
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>

namespace std { inline namespace __ac {

namespace {

// The count lives in front of the characters.
const char* make_message(const char* s, size_t n) {
  char* block = static_cast<char*>(::operator new(sizeof(long) + n + 1));
  *reinterpret_cast<long*>(block) = 1;
  __builtin_memcpy(block + sizeof(long), s, n);
  block[sizeof(long) + n] = 0;
  return block + sizeof(long);
}
long* count_of(const char* msg) {
  return reinterpret_cast<long*>(const_cast<char*>(msg) - sizeof(long));
}
const char* share(const char* msg) noexcept {
  __atomic_add_fetch(count_of(msg), 1, __ATOMIC_RELAXED);
  return msg;
}
void release(const char* msg) noexcept {
  if (__atomic_sub_fetch(count_of(msg), 1, __ATOMIC_ACQ_REL) == 0)
    ::operator delete(count_of(msg));
}

}

#define ERROR_BASE(name)                                                        \
  name::name(const string& what) : __msg(make_message(what.data(), what.size())) {} \
  name::name(const char* what) : __msg(make_message(what, strlen(what))) {}     \
  name::name(const name& o) noexcept : exception(o), __msg(share(o.__msg)) {}   \
  name& name::operator=(const name& o) noexcept {                               \
    const char* m = share(o.__msg);                                             \
    release(__msg);                                                             \
    __msg = m;                                                                  \
    return *this;                                                               \
  }                                                                             \
  name::~name() noexcept { release(__msg); }                                    \
  const char* name::what() const noexcept { return __msg; }
ERROR_BASE(logic_error)
ERROR_BASE(runtime_error)

domain_error::~domain_error() noexcept {}
invalid_argument::~invalid_argument() noexcept {}
length_error::~length_error() noexcept {}
out_of_range::~out_of_range() noexcept {}
range_error::~range_error() noexcept {}
overflow_error::~overflow_error() noexcept {}
underflow_error::~underflow_error() noexcept {}

}}
