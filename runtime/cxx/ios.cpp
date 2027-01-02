// ios_base and the instantiations of the stream templates.
#include <cstdlib>
#include <cstring>
#include <ios>
#include <istream>
#include <new>
#include <ostream>
#include <sstream>
#include <streambuf>

namespace std { inline namespace __ac {

namespace {
struct iostream_cat : error_category {
  constexpr iostream_cat() noexcept = default;
  const char* name() const noexcept override { return "iostream"; }
  string message(int ev) const override {
    return ev == int(io_errc::stream) ? "iostream error" : "Unknown error";
  }
};
union immortal_cat {
  iostream_cat object;
  constexpr immortal_cat() : object() {}
  ~immortal_cat() {}
} cat_object;

struct slot {
  long i;
  void* p;
};
struct callback {
  ios_base::event_callback fn;
  int index;
};

template<class T> void grow(T*& array, int& size, int need) {
  T* p = static_cast<T*>(realloc(array, need * sizeof(T)));
  if (!p)
    __throw_bad_alloc();
  memset(p + size, 0, (need - size) * sizeof(T));
  array = p;
  size = need;
}
}

const error_category& iostream_category() noexcept { return cat_object.object; }

ios_base::failure::failure(const string& what, const error_code& ec) : system_error(ec, what) {}
ios_base::failure::failure(const char* what, const error_code& ec) : system_error(ec, what) {}
ios_base::failure::~failure() noexcept {}

struct ios_base::__extra {
  slot* slots = nullptr;
  int nslots = 0;
  callback* calls = nullptr;
  int ncalls = 0;
  ~__extra() {
    free(slots);
    free(calls);
  }
};

ios_base::~ios_base() {
  __fire(erase_event);
  delete __more;
}

ios_base::__extra& ios_base::__need_extra() {
  if (!__more)
    __more = new __extra;
  return *__more;
}
int ios_base::xalloc() {
  static int next;
  return __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED);
}
long& ios_base::iword(int i) {
  __extra& e = __need_extra();
  if (i >= e.nslots)
    grow(e.slots, e.nslots, i + 1);
  return e.slots[i].i;
}
void*& ios_base::pword(int i) {
  __extra& e = __need_extra();
  if (i >= e.nslots)
    grow(e.slots, e.nslots, i + 1);
  return e.slots[i].p;
}
void ios_base::register_callback(event_callback fn, int index) {
  __extra& e = __need_extra();
  grow(e.calls, e.ncalls, e.ncalls + 1);
  e.calls[e.ncalls - 1] = {fn, index};
}
void ios_base::__fire(event ev) noexcept {
  if (__more)
    for (int i = __more->ncalls; i--;)
      __more->calls[i].fn(ev, *this, __more->calls[i].index);
}
locale ios_base::imbue(const locale& loc) {
  locale old = __loc;
  __loc = loc;
  return old;
}
void ios_base::__copy_format(const ios_base& o) {
  __flags = o.__flags;
  __precision = o.__precision;
  __width = o.__width;
  __loc = o.__loc;
  delete __more;
  __more = nullptr;
  if (const __extra* from = o.__more) {
    __extra& e = __need_extra();
    if (from->nslots) {
      grow(e.slots, e.nslots, from->nslots);
      memcpy(e.slots, from->slots, from->nslots * sizeof(slot));
    }
    if (from->ncalls) {
      grow(e.calls, e.ncalls, from->ncalls);
      memcpy(e.calls, from->calls, from->ncalls * sizeof(callback));
    }
  }
}
void ios_base::__move_base(ios_base& o) noexcept {
  __flags = o.__flags;
  __precision = o.__precision;
  __width = o.__width;
  __state = o.__state;
  __except = o.__except;
  __loc = o.__loc;
  delete __more;
  __more = o.__more;
  o.__more = nullptr;
}
void ios_base::__swap_base(ios_base& o) noexcept {
  using __ac::swap;
  swap(__flags, o.__flags);
  swap(__precision, o.__precision);
  swap(__width, o.__width);
  swap(__state, o.__state);
  swap(__except, o.__except);
  swap(__loc, o.__loc);
  swap(__more, o.__more);
}
void ios_base::__fail() {
#if defined(__cpp_exceptions)
  throw failure("basic_ios::clear");
#else
  abort();
#endif
}

template class basic_ios<char>;
template class basic_ios<wchar_t>;
template class basic_streambuf<char>;
template class basic_streambuf<wchar_t>;
template class basic_ostream<char>;
template ostream& operator<<(ostream&, const string&);
template ostream& operator<<(ostream&, string_view);
template class basic_ostream<wchar_t>;
template class basic_istream<char>;
template class basic_istream<wchar_t>;
template class basic_iostream<char>;
template class basic_iostream<wchar_t>;
template class basic_stringbuf<char>;
template class basic_stringbuf<wchar_t>;
template class basic_istringstream<char>;
template class basic_ostringstream<char>;
template class basic_stringstream<char>;

}}
