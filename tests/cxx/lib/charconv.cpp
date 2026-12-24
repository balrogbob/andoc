// <charconv>, <system_error>, <complex> and <bitset>.
#include <bitset>
#include <charconv>
#include <climits>
#include <cmath>
#include <complex>
#include <cstring>
#include <string>
#include <system_error>
#include <test.h>

template<class T> static void out_int(T v, int base = 10) {
  char buf[80];
  auto r = std::to_chars(buf, buf + sizeof buf, v, base);
  CHECK(r.ec == std::errc());
  *r.ptr = 0;
  T back{};
  auto f = std::from_chars(buf, r.ptr, back, base);
  CHECK(f.ec == std::errc() && f.ptr == r.ptr && back == v);
  std::printf("%s ", buf);
}
template<class T> static void in_int(const char* s) {
  T v = 42;
  auto r = std::from_chars(s, s + std::strlen(s), v);
  std::printf("%lld/%d/%d ", (long long)v, int(r.ptr - s), int(r.ec == std::errc()) +
              2 * int(r.ec == std::errc::result_out_of_range));
}

template<class T> static void out_float(T v) {
  char buf[400];
  auto put = [&](std::to_chars_result r) {
    CHECK(r.ec == std::errc());
    *r.ptr = 0;
    std::printf("%s|", buf);
  };
  put(std::to_chars(buf, buf + 399, v));
  put(std::to_chars(buf, buf + 399, v, std::chars_format::scientific));
  put(std::to_chars(buf, buf + 399, v, std::chars_format::fixed));
  put(std::to_chars(buf, buf + 399, v, std::chars_format::general));
  put(std::to_chars(buf, buf + 399, v, std::chars_format::fixed, 3));
  put(std::to_chars(buf, buf + 399, v, std::chars_format::scientific, 2));
  put(std::to_chars(buf, buf + 399, v, std::chars_format::general, 4));
  std::printf("\n");
}
static void in_float(const char* s, std::chars_format fmt = std::chars_format::general) {
  double v = 42;
  auto r = std::from_chars(s, s + std::strlen(s), v, fmt);
  std::printf("%g/%d/%d ", v, int(r.ptr - s), int(r.ec == std::errc()) +
              2 * int(r.ec == std::errc::result_out_of_range));
}

static void charconv() {
  out_int(0);
  out_int(-1);
  out_int(INT_MIN);
  out_int(LLONG_MAX);
  out_int(ULLONG_MAX);
  out_int(LLONG_MIN, 16);
  out_int(255u, 2);
  out_int(static_cast<signed char>(-128));
  out_int(static_cast<unsigned short>(65535), 36);
  std::printf("\n");
  in_int<int>("123abc");
  in_int<int>("-5");
  in_int<int>("+5");
  in_int<int>(" 5");
  in_int<int>("2147483648");
  in_int<int>("-2147483648");
  in_int<unsigned>("-1");
  in_int<signed char>("128");
  in_int<long>("");
  std::printf("\n");
  char small[2];
  CHECK(std::to_chars(small, small + 2, 123).ec == std::errc::value_too_large);
  CHECK(std::to_chars(small, small + 2, 1.25).ec == std::errc::value_too_large);

  for (double v : {0.0, -0.0, 1.0, -2.5, 0.1, 100.0, 1e5, 1e-4, 1e-5, 123456.0, 1234567.0,
                   1e15, 1e16, 1e22, 1e23, 3.14159265358979, 5e-324, 1.7976931348623157e308,
                   100.5, 12345678.9, 1e100, -1e-300})
    out_float(v);
  for (float v : {0.1f, 16777216.0f, 3.4028235e38f, 1.5e-45f, 1234.5f})
    out_float(v);
  out_float(2.5L);
  out_float(double(INFINITY));
  out_float(-double(INFINITY));
  in_float("1.5x");
  in_float("-.5");
  in_float("5.");
  in_float("+1");
  in_float(" 1");
  in_float("1e");
  in_float("1e+2");
  in_float("1e+2", std::chars_format::fixed);
  in_float("12", std::chars_format::scientific);
  in_float("0x1p3");
  in_float("1.8p1", std::chars_format::hex);
  in_float("1e999");
  in_float("-inf");
  in_float("infinityx");
  in_float("nanx");
  in_float("in");
  in_float(".");
  std::printf("\n");
}

static void system_error() {
  std::error_code ok;
  CHECK(!ok && ok.value() == 0 && ok.category() == std::system_category());
  std::error_code ec = std::make_error_code(std::errc::no_such_file_or_directory);
  CHECK(ec && ec.value() == ENOENT && ec.category() == std::generic_category());
  CHECK(ec == std::errc::no_such_file_or_directory && ec != std::errc::permission_denied);
  std::error_code sys(ENOENT, std::system_category());
  CHECK(sys == std::errc::no_such_file_or_directory && sys != ec);
  std::error_condition cond = sys.default_error_condition();
  CHECK(cond.category() == std::generic_category() && cond == ec);
  std::printf("%s|%s|%s|%s\n", ec.message().c_str(), ec.category().name(),
              sys.category().name(), cond.message().c_str());
  try {
    throw std::system_error(sys, "open");
  } catch (const std::runtime_error& e) {
    std::printf("%s\n", e.what());
  }
  try {
    throw std::system_error(EACCES, std::generic_category());
  } catch (const std::system_error& e) {
    CHECK(e.code() == std::errc::permission_denied);
    std::printf("%s\n", e.what());
  }
  ec.clear();
  CHECK(!ec);
  CHECK(std::hash<std::error_code>()(sys) != std::hash<std::error_code>()(ec));
}

static void show(std::complex<double> z) { std::printf("(%.9g,%.9g) ", z.real(), z.imag()); }
static void complex() {
  using C = std::complex<double>;
  C a(1, 2), b(3, -4);
  CHECK(a + b == C(4, -2) && a * b == C(11, 2) && -a == C(-1, -2));
  CHECK(std::conj(a) == C(1, -2) && std::norm(b) == 25);
  show(a + b);
  show(a - b);
  show(a * b);
  show(a / b);
  show(a + 1.0);
  show(2.0 / a);
  std::printf("\n%.9g %.9g\n", std::abs(b), std::arg(a));
  show(std::exp(a));
  show(std::log(a));
  show(std::log10(a));
  show(std::sqrt(a));
  show(std::sqrt(C(-4, 0)));
  show(std::pow(a, b));
  show(std::pow(a, 2.5));
  show(std::polar(2.0, 0.5));
  std::printf("\n");
  for (C z : {C(0.5, 0.25), C(-1.5, 2.0)}) {
    show(std::sin(z));
    show(std::cos(z));
    show(std::tan(z));
    show(std::sinh(z));
    show(std::cosh(z));
    show(std::tanh(z));
    show(std::asin(z));
    show(std::acos(z));
    show(std::atan(z));
    show(std::asinh(z));
    show(std::acosh(z));
    show(std::atanh(z));
    std::printf("\n");
  }
  std::complex<float> f = std::complex<float>(1.5f, 0);
  C widened = f;
  CHECK(widened == 1.5 && std::real(f) == 1.5f && std::imag(2) == 0);
  using namespace std::literals;
  CHECK(2.0i == C(0, 2) && 3if == std::complex<float>(0, 3));
}

static void bits() {
  std::bitset<8> a(0b10110010ull), b(std::string("1111"));
  CHECK(a.count() == 4 && a.size() == 8 && a.test(1) && !a[0] && a.any() && !a.all());
  std::printf("%s %s %s\n", a.to_string().c_str(), (a & b).to_string().c_str(),
              (~a | b).to_string('.', 'x').c_str());
  std::printf("%lu %llu %s %s\n", (a ^ b).to_ulong(), (a << 3).to_ullong(),
              (a >> 3).to_string().c_str(), std::bitset<4>("1010").to_string().c_str());
  std::bitset<200> big(0xffffffffffffffffull);
  big <<= 100;
  CHECK(big.count() == 64 && big[100] && big[163] && !big[99] && !big[164]);
  big >>= 37;
  CHECK(big[63] && big[126] && !big[127] && big.count() == 64);
  big.set();
  CHECK(big.all() && big.count() == 200);
  big.reset(5).flip(6);
  CHECK(big.count() == 198);
  CHECK_THROWS(big.to_ulong(), std::overflow_error);
  CHECK_THROWS(big.set(200), std::out_of_range);
  CHECK_THROWS(std::bitset<4>(std::string("12")), std::invalid_argument);
  big.reset();
  CHECK(big.none() && big == std::bitset<200>());
  a[0] = true;
  a[1].flip();
  CHECK(a.to_ulong() == 0b10110001);
  CHECK(std::hash<std::bitset<8>>()(a) == std::hash<std::bitset<8>>()(a));
}

int main() {
  charconv();
  system_error();
  complex();
  bits();
}
