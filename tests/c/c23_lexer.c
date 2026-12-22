/* Tokens and preprocessing of C23: digit separators, binary constants, u8
 * characters, universal character names, __VA_OPT__, #elifdef, #warning,
 * __has_include, __has_c_attribute. */
#include <stddef.h>
#include <limits.h>
#include "test.h"

/* digit separators */
static_assert(1'000'000 == 1000000 && 0x7fff'ffff == INT_MAX && 0b1010'0101 == 0xa5 && 0'17 == 15);
static_assert(1'2.3'4e1'0 == 12.34e10 && 0x1'0.8p1'0 == 16.5 * 1024);
#if 1'0 != 10 || 0b1'1 != 3
#error "separators in #if"
#endif
/* a pp-number takes the ' of a separator, not that of a character constant */
#define COUNT(...) COUNT_(__VA_ARGS__, 3, 2, 1)
#define COUNT_(a, b, c, n, ...) n
static_assert(COUNT(1'2,'3','4') == 3);

/* u8, char16_t, char32_t */
static_assert(_Generic(u8'a', unsigned char: 1) && u8'a' == 97 && sizeof(u8'a') == 1);
static_assert(_Generic(u8"a", unsigned char *: 1) && sizeof(u8"\u00e9") == 3);
static_assert(u'\u00e9' == 0xe9 && U'\U0001F600' == 0x1F600 && sizeof(u"\U0001F600") == 6);
static const unsigned char u8_uchar[] = u8"\u20ac";
static const char u8_char[] = u8"\u20ac";
static_assert('\'' == 39 && '"' == 34 && '\?' == 63 && '\x41' == 'A' && '\101' == 'A');

/* identifiers */
static int \u00e9t\u00e9 = 7;
#define STR(x) #x
#define XSTR(x) STR(x)

/* __VA_OPT__ */
#define F(a, ...) sum(a __VA_OPT__(,) __VA_ARGS__, -1)
#define G(X, ...) STR(X __VA_OPT__(opt X(__VA_ARGS__)))
#define EMPTY
#define H(...) __VA_OPT__(1) + 0
#define CAT(a, ...) a##__VA_OPT__(b##a c)##x
static int sum(int first, ...) {
  __builtin_va_list ap;
  int s = first;
  if (first < 0)
    return 0;
  __builtin_va_start(ap, first);
  for (int v; (v = __builtin_va_arg(ap, int)) >= 0;)
    s += v;
  __builtin_va_end(ap);
  return s;
}

/* conditionals */
#define DEFINED
#ifdef NOT_DEFINED
#error
#elifndef NOT_DEFINED
enum { BRANCH = 1 };
#elifdef DEFINED
#error
#endif
#ifdef DEFINED
enum { FIRST = 1 };
#elifdef 1 + this is not checked in a skipped group
#endif
#if __has_include(<limits.h>) && !__has_include("no/such/file.h") && __has_include(XSTR(test.h))
enum { INCLUDES = 1 };
#endif
#if 0
don't look at 'this, "or this, 0b2 1''2 @
#endif
#if !defined(__has_embed) || !defined(__has_c_attribute) || !defined(__has_include)
#error
#endif
#if __has_c_attribute(nodiscard) < 202003L || __has_c_attribute(__fallthrough__) < 201910L || \
    __has_c_attribute(maybe_unused) < 202106L || __has_c_attribute(deprecated) < 201904L ||   \
    __has_c_attribute(noreturn) < 202202L || __has_c_attribute(reproducible) < 202207L ||     \
    __has_c_attribute(unsequenced) < 202207L || __has_c_attribute(no_such) != 0
#error
#endif
#if true != 1 || false != 0 || !true || nullptr
#error "true and false are not replaced in #if"
#endif
static_assert(__STDC_VERSION__ == 202311L && __STDC_UTF_16__ == 1 && __STDC_UTF_32__ == 1);

int main(void) {
  ASSERT(5000000000, 5'000'000'000);
  ASSERT(0xe2, u8_uchar[0]);
  ASSERT(0xac, (unsigned char)u8_char[2]);
  ASSERT(4, sizeof(u8_char));
  ASSERT(7, \U000000e9t\u00e9);
  ASSERT_STR("été", STR(été));
  ASSERT(6, F(1, 2, 3));
  ASSERT(1, F(1));
  ASSERT(1, F(1,));
  ASSERT(3, F(1, EMPTY 2));
  ASSERT(1, H(EMPTY x));
  ASSERT(0, H(EMPTY EMPTY));
  ASSERT(0, H());
  ASSERT_STR("a opt a(b, c)", G(a, b, c));
  ASSERT_STR("a", G(a));
  ASSERT_STR("aba cx", XSTR(CAT(a, 1)));
  ASSERT_STR("ax", XSTR(CAT(a)));
  ASSERT(3, BRANCH + FIRST + INCLUDES);
  printf("OK\n");
  return 0;
}
