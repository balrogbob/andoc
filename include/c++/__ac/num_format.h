// Number formatting for the streams, in the "C" locale.
#ifndef _AC_NUM_FORMAT_H
#define _AC_NUM_FORMAT_H

#include <__ac/config.h>

__AC_BEGIN
namespace __detail {

inline constexpr size_t __int_chars = 72;
// Writes at the end of buf; returns the first character. `prefix` gets the
// length of the sign or base prefix.
const char* __format_int(char (&buf)[__int_chars], unsigned long long magnitude,
                         bool negative, bool is_signed, unsigned flags, size_t& prefix);

// A floating-point number as text.
class __float_text {
  char __small[64];
  char* __big = nullptr;
  size_t __n = 0;

  template<class T> void __format(T v, unsigned flags, ptrdiff_t precision, bool longer);

public:
  __float_text(double v, unsigned flags, ptrdiff_t precision);
  __float_text(long double v, unsigned flags, ptrdiff_t precision);
  __float_text(const __float_text&) = delete;
  ~__float_text();
  const char* data() const { return __big ? __big : __small; }
  size_t size() const { return __n; }
  size_t prefix() const;
};

}
__AC_END

#endif
