// The C library headers in C++: names in std, overloads of math.
#include <cassert>
#include <cctype>
#include <cerrno>
#include <cfloat>
#include <cinttypes>
#include <climits>
#include <clocale>
#include <cmath>
#include <csignal>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <math.h>
#include <stdlib.h>
#include <type_traits>
#include <test.h>

static int sum(int n, ...) {
  std::va_list ap;
  va_start(ap, n);
  int s = 0;
  while (n--)
    s += va_arg(ap, int);
  va_end(ap);
  return s;
}

int main() {
  static_assert(std::is_same_v<decltype(std::sin(1.0f)), float>);
  static_assert(std::is_same_v<decltype(std::sin(1)), double>);
  static_assert(std::is_same_v<decltype(std::sin(1.0L)), long double>);
  static_assert(std::is_same_v<decltype(std::pow(2.0f, 2)), double>);
  static_assert(std::is_same_v<decltype(std::pow(2.0f, 2.0f)), float>);
  static_assert(std::is_same_v<decltype(std::abs(-1L)), long>);
  static_assert(std::is_same_v<decltype(std::abs(-1.5f)), float>);
  static_assert(std::is_same_v<decltype(abs(-1.5)), double>);
  static_assert(std::is_same_v<decltype(::fabs(-1.5f)), float>);
  CHECK(std::abs(-3) == 3 && std::abs(-3.5) == 3.5 && abs(-7LL) == 7);
  CHECK(std::isnan(std::nan("")) && isnan(NAN) && !std::isnan(1) && std::isinf(HUGE_VALF));
  CHECK(std::isfinite(1.0L) && std::signbit(-0.0) && std::isnormal(1.0f));
  CHECK(std::fpclassify(0.0) == FP_ZERO && fpclassify(1.0f) == FP_NORMAL);
  CHECK(std::isless(1, 2.0) && !std::isgreater(NAN, 1));
  std::printf("%.6f %.6f %.6f %.6Lf\n", std::sqrt(2.0), std::exp(1.0f), std::log2(8),
              std::cbrt(27.0L));
  std::printf("%.3f %.3f %.3f %g\n", std::hypot(3.0, 4.0), std::hypot(1.0, 2.0, 2.0),
              std::fmod(7.5f, 2), std::copysign(3, -1.0));
  std::printf("%g %g %g %Lg %ld\n", std::floor(-1.5), std::ceil(-1.5f), std::round(2.5),
              std::trunc(-2.7L), std::lround(2.5f));
  int e;
  double whole;
  double m = std::frexp(8.0f, &e);
  double frac = std::modf(3.25, &whole);
  std::printf("%g %d %g %g %g\n", m, e, frac, whole, std::ldexp(1.5f, 3));

  char buf[64];
  std::memset(buf, 0, sizeof buf);
  std::strcpy(buf, "hello");
  std::strcat(buf, " world");
  CHECK(std::strlen(buf) == 11 && std::strchr(buf, 'w') == buf + 6);
  CHECK(std::memcmp(buf, "hello", 5) == 0 && std::isalpha('a') && std::toupper('a') == 'A');
  std::snprintf(buf, sizeof buf, "%" PRIu64 " %zu", std::uint64_t(1) << 40, sizeof(std::int32_t));
  std::puts(buf);
  CHECK(std::atoi("42") == 42 && std::strtol("ff", nullptr, 16) == 255);
  CHECK(std::wcslen(L"abc") == 3 && std::iswdigit(L'1'));
  CHECK(std::setlocale(LC_ALL, nullptr) != nullptr && sum(3, 1, 2, 3) == 6);
  std::max_align_t ma{};
  (void)ma;
  std::byte b{5};
  b <<= 2;
  CHECK(std::to_integer<int>(b | std::byte{1}) == 21);
  std::time_t t = 0;
  std::strftime(buf, sizeof buf, "%Y-%m-%d", std::gmtime(&t));
  std::puts(buf);
  std::printf("%d %d %d\n", INT_MAX, DBL_DIG, int(sizeof(std::ptrdiff_t)));
}
