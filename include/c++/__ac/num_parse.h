// Number parsing for the streams: which characters belong to a number, and
// what they mean.
#ifndef _AC_NUM_PARSE_H
#define _AC_NUM_PARSE_H

#include <__ac/config.h>

__AC_BEGIN
namespace __detail {

// The characters of one number.
class __token {
  char __small[64];
  char* __big = nullptr;
  size_t __n = 0, __cap = sizeof __small;

  void __grow();

public:
  __token() = default;
  __token(const __token&) = delete;
  ~__token() {
    if (__big)
      __grow_free();
  }
  void __grow_free();
  void push(char c) {
    if (__n + 1 >= __cap)
      __grow();
    (__big ? __big : __small)[__n++] = c;
  }
  const char* c_str() {
    char* p = __big ? __big : __small;
    p[__n] = 0;
    return p;
  }
};

class __int_scan {
  int __base;  // 0: by the prefix
  int __state = 0;

public:
  explicit __int_scan(int base) : __base(base) {}
  int base() const { return __base ? __base : 10; }
  bool accept(char c);
};

class __float_scan {
  int __state = 0;
  bool __hex = false, __digits = false, __dot = false, __zero = false;

public:
  bool accept(char c);
};

// Gives the value, or for an out of range or empty token a clamped one or 0
// with ok false. `max` is the type's largest value.
unsigned long long __to_integer(__token& t, int base, bool is_signed, unsigned long long max,
                                bool& ok);
bool __to_floating(__token& t, float& v);
bool __to_floating(__token& t, double& v);
bool __to_floating(__token& t, long double& v);

}
__AC_END

#endif
