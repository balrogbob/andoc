// locale and the "C" locale's facets.
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <__ac/locale_core.h>

namespace std { inline namespace __ac {

locale::facet::~facet() {}

int locale::id::__index() noexcept {
  static int last;
  int i = __atomic_load_n(&__i, __ATOMIC_ACQUIRE);
  if (!i) {
    int next = __atomic_add_fetch(&last, 1, __ATOMIC_RELAXED);
    // Another thread may have been first; then i is its number.
    if (__atomic_compare_exchange_n(&__i, &i, next, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE))
      i = next;
  }
  return i;
}

namespace __detail {
struct __locale_imp {
  int refs;
  int size;
  const locale::facet* facets[1];  // `size` of them, by id

  static void hold(const locale::facet* f) {
    if (f)
      __atomic_add_fetch(&f->__refs, 1, __ATOMIC_RELAXED);
  }
  static void drop(const locale::facet* f) {
    if (f && __atomic_sub_fetch(&f->__refs, 1, __ATOMIC_ACQ_REL) == 0)
      delete f;
  }
  static void add(__locale_imp* p) {
    if (p)
      __atomic_add_fetch(&p->refs, 1, __ATOMIC_RELAXED);
  }
  static void release(__locale_imp* p) {
    if (p && __atomic_sub_fetch(&p->refs, 1, __ATOMIC_ACQ_REL) == 0) {
      for (int i = 0; i < p->size; i++)
        drop(p->facets[i]);
      free(p);
    }
  }
};
}
using __detail::__locale_imp;

namespace {
__locale_imp* global_imp;
}

__locale_imp* locale::__with(__locale_imp* base, facet* f, int i) {
  if (!f) {
    __locale_imp::add(base);
    return base;
  }
  int size = base ? base->size : 0;
  if (size <= i)
    size = i + 1;
  auto* p = static_cast<__locale_imp*>(
      calloc(1, sizeof(__locale_imp) + size * sizeof(const facet*)));
  if (!p)
    __throw_bad_alloc();
  p->refs = 1;
  p->size = size;
  for (int k = 0; base && k < base->size; k++)
    p->facets[k] = base->facets[k];
  p->facets[i] = f;
  for (int k = 0; k < size; k++)
    __locale_imp::hold(p->facets[k]);
  return p;
}

locale::locale() noexcept : __imp(global_imp) { __locale_imp::add(__imp); }
locale::locale(const locale& o) noexcept : __imp(o.__imp) { __locale_imp::add(__imp); }
locale::locale(const char* name) : __imp(nullptr) {
  if (!name || (*name && strcmp(name, "C") && strcmp(name, "POSIX")))
    __throw_runtime_error("locale: only the C locale exists");
}
locale::~locale() { __locale_imp::release(__imp); }
locale& locale::operator=(const locale& o) noexcept {
  __locale_imp::add(o.__imp);
  __locale_imp::release(__imp);
  __imp = o.__imp;
  return *this;
}
locale locale::global(const locale& loc) {
  locale old;
  __locale_imp::add(loc.__imp);
  __locale_imp::release(global_imp);
  global_imp = loc.__imp;
  return old;
}
const locale& locale::classic() {
  static const locale c(static_cast<__locale_imp*>(nullptr));
  return c;
}
const locale::facet* locale::__find(int i) const noexcept {
  return __imp && i < __imp->size ? __imp->facets[i] : nullptr;
}

locale::id ctype<char>::id;
locale::id ctype<wchar_t>::id;
template class numpunct<char>;
template class numpunct<wchar_t>;

namespace {
struct c_table {
  ctype_base::mask m[256];
  constexpr c_table() : m() {
    using B = ctype_base;
    for (int c = 0; c < 128; c++) {
      B::mask v = 0;
      bool upper = c >= 'A' && c <= 'Z', lower = c >= 'a' && c <= 'z';
      bool digit = c >= '0' && c <= '9';
      if (c == ' ' || (c >= '\t' && c <= '\r'))
        v |= B::space;
      if (c == ' ' || c == '\t')
        v |= B::blank;
      v |= c < 32 || c == 127 ? B::cntrl : B::print;
      if (upper)
        v |= B::upper | B::alpha;
      if (lower)
        v |= B::lower | B::alpha;
      if (digit)
        v |= B::digit;
      if (digit || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))
        v |= B::xdigit;
      if (c > 32 && c < 127 && !upper && !lower && !digit)
        v |= B::punct;
      m[c] = v;
    }
  }
};
constexpr c_table classic_masks;

// The facets of the "C" locale are never destroyed.
template<class T>
struct immortal : T {
  immortal() : T(1) {}
};
struct narrow_ctype : ctype<char> {
  narrow_ctype() : ctype<char>(nullptr, false, 1) {}
};
template<class T> const T& forever() {
  alignas(T) static unsigned char storage[sizeof(T)];
  static const T* p = ::new (storage) T;
  return *p;
}
}

const ctype_base::mask* ctype<char>::classic_table() noexcept { return classic_masks.m; }
ctype<char>::~ctype() {}
char ctype<char>::do_toupper(char c) const {
  return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}
char ctype<char>::do_tolower(char c) const {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

ctype<wchar_t>::~ctype() {}
bool ctype<wchar_t>::do_is(mask m, wchar_t c) const {
  return ((m & space) && iswspace(c)) || ((m & print) && iswprint(c)) ||
         ((m & cntrl) && iswcntrl(c)) || ((m & upper) && iswupper(c)) ||
         ((m & lower) && iswlower(c)) || ((m & alpha) && iswalpha(c)) ||
         ((m & digit) && iswdigit(c)) || ((m & punct) && iswpunct(c)) ||
         ((m & xdigit) && iswxdigit(c)) || ((m & blank) && iswblank(c));
}
wchar_t ctype<wchar_t>::do_toupper(wchar_t c) const { return towupper(c); }
wchar_t ctype<wchar_t>::do_tolower(wchar_t c) const { return towlower(c); }

namespace __detail {
template<> const ctype<char>* __classic_facet<ctype<char>>() noexcept {
  return &forever<narrow_ctype>();
}
template<> const ctype<wchar_t>* __classic_facet<ctype<wchar_t>>() noexcept {
  return &forever<immortal<ctype<wchar_t>>>();
}
template<> const numpunct<char>* __classic_facet<numpunct<char>>() noexcept {
  return &forever<immortal<numpunct<char>>>();
}
template<> const numpunct<wchar_t>* __classic_facet<numpunct<wchar_t>>() noexcept {
  return &forever<immortal<numpunct<wchar_t>>>();
}
}

}}
