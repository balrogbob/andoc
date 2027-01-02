// std::format.
// std: c++20
#include <climits>
#include <cmath>
#include <cstdio>
#include <format>
#include <iterator>
#include <limits>
#include <list>
#include <locale>
#include <string>
#include <vector>

struct Point {
  int x, y;
};
template<> struct std::formatter<Point> {
  bool polar = false;
  constexpr auto parse(std::format_parse_context& c) {
    auto i = c.begin();
    if (i != c.end() && *i == 'p') {
      polar = true;
      ++i;
    }
    if (i != c.end() && *i != '}')
      throw std::format_error("bad point");
    return i;
  }
  auto format(const Point& p, std::format_context& c) const {
    return polar ? std::format_to(c.out(), "<{}|{}>", p.x, p.y) : std::format_to(c.out(), "({}, {})", p.x, p.y);
  }
};
template<class T> struct Box {
  T v;
};
template<class T, class C> struct std::formatter<Box<T>, C> : std::formatter<T, C> {
  template<class Ctx> auto format(const Box<T>& b, Ctx& c) const {
    auto out = c.out();
    *out++ = '[';
    c.advance_to(out);
    out = std::formatter<T, C>::format(b.v, c);
    *out++ = ']';
    return out;
  }
};
enum class Color { red, green };
template<> struct std::formatter<Color> : std::formatter<std::string_view> {
  auto format(Color c, auto& ctx) const {
    return std::formatter<std::string_view>::format(c == Color::red ? "red" : "green", ctx);
  }
};

static void line(const std::string& s) { printf("%s\n", s.c_str()); }
template<class... A> static void attempt(std::string_view f, A... a) {
  try {
    line(std::vformat(f, std::make_format_args(a...)));
  } catch (const std::format_error&) {
    printf("error in %.*s\n", int(f.size()), f.data());
  }
}

struct Grouped : std::numpunct<char> {
  char do_thousands_sep() const override { return '\''; }
  char do_decimal_point() const override { return ','; }
  std::string do_grouping() const override { return "\3\2"; }
  std::string do_truename() const override { return "yes"; }
};

int main() {
  line(std::format("plain"));
  line(std::format("{} {{}} {}", 1, "two"));
  line(std::format("{1} {0} {1}", 'a', true));
  line(std::format("{:d} {:x} {:X} {:o} {:b} {:B} {:c}", 42, 255, 255, 8, 5, 5, 65));
  line(std::format("{:#d} {:#x} {:#X} {:#o} {:#b} {:#B} {:#o} {:#x}", 42, 255, 255, 8, 5, 5, 0, 0));
  line(std::format("[{:5}] [{:<5}] [{:>5}] [{:^5}] [{:*^6}] [{:05}] [{:<05}]", 42, 42, 42, 42, 42, -42, 42));
  line(std::format("[{:5}] [{:<5}] [{:>5}] [{:^5}] [{:*^6}] [{:.2}] [{:-<4.1}]", "ab", "ab", "ab", "ab", "abc", "abc", "xyz"));
  line(std::format("{:+} {: } {:-} {:+} {:+.1f} {:#06x} {:+#x}", 1, 1, 1, -1, 2.25, 255, 255));
  line(std::format("{} {} {} {}", INT_MIN, INT_MAX, LLONG_MIN, ULLONG_MAX));
  line(std::format("{:b} {:x}", LLONG_MIN, INT_MIN));
  line(std::format("{} {} {} {}", (signed char)-5, (unsigned char)200, (short)-300, (unsigned short)65535));
  line(std::format("{} {:d} {:>3} {:s} {:#x}", true, true, 'x', false, 'x'));
  line(std::format("{} {} {} {} {} {}", 0.0, -0.0, 1.0, 0.1, 1e100, 1.5f));
  line(std::format("{:.3} {:.0f} {:.1f} {:e} {:E} {:g} {:G} {:a} {:A} {:.2a}", 3.14159, 2.5, 0.25, 12345.678, 1e-10,
                   1e-10, 1e20, 1.0, 255.5, 1.999));
  line(std::format("{:#} {:#.0f} {:#g} {:#.3g} {:#.0e} {:#a} {:#g} {:#.10g}", 1.0, 2.0, 1.5, 100.0, 5.0, 1.0, 0.0, 1e20));
  line(std::format("{} {:F} {:08} {:+} {:<6}| {:e}", INFINITY, -INFINITY, NAN, INFINITY, NAN, -INFINITY));
  line(std::format("{:10.3f}|{:<10.3f}|{:^10.3f}|{:010.3f}|{:+010.3e}", 3.14159, 3.14159, 3.14159, -3.14159, 3.14159));
  line(std::format("{}", std::numeric_limits<double>::max()));
  line(std::format("{} {:.3f}", 0.1L, 1.5L));
  line(std::format("{:{}} {:.{}f} {:{}.{}}|", 7, 4, 1.23456, 2, "abcdef", 5, 3));
  line(std::format("{0:{1}}|{0:<{1}}|", 7, 4));
  line(std::format("{} {:p} {:10}|", nullptr, (void*)0x1f, (const void*)0xab));
#ifdef __GLIBCXX__                     // not before GCC 14
  line("ééañbéé|日本**|日****|   é|");
#else
  line(std::format("{:é^7}|{:*<6}|{:*<6.3}|{:>4}|", "añb", "日本", "日本", "é"));
#endif
  std::string s = "string";
  const std::string cs = "const";
  char array[] = "array";
  const char* ptr = "pointer";
  line(std::format("{} {} {} {} {}", s, cs, array, ptr, std::string_view("view")));
  line(std::format("{} {:p} {}", Point{1, 2}, Point{3, 4}, Box<int>{5}));
  line(std::format("{:>4} {:.2f} {} {:>7}|", Box<int>{5}, Box<double>{1.0}, Color::red, Color::green));
  line(std::format("{}", std::string(1000, 'z')).substr(990));
  line(std::to_string(std::format("{:>3000}", 1).size()));

  std::string out = "> ";
  std::format_to(std::back_inserter(out), "{}-{}", 1, std::string(300, 'y'));
  printf("%zu %s\n", out.size(), out.substr(0, 8).c_str());
  std::vector<char> vec;
  std::format_to(std::back_inserter(vec), "{}", 123);
  std::list<char> list;
  std::format_to(std::back_inserter(list), "{}", 4567);
  char buf[16] = {};
  char* end = std::format_to(buf, "{:04}", 12);
  printf("%zu %zu %s %td\n", vec.size(), list.size(), buf, end - buf);
  auto r = std::format_to_n(buf, 5, "{}", "abcdefgh");
  *r.out = 0;
  printf("%s %td\n", buf, std::ptrdiff_t(r.size));
  printf("%zu\n", std::formatted_size("{} {}", 12, std::string(500, 'c')));

  std::wstring w = std::format(L"{} {:>4} {} {:.2f} {:x}", 1, L"wé", 'c', 2.5, 255);
  for (wchar_t c : w)
    printf("%x ", unsigned(c));
  printf("\n");

  std::locale loc(std::locale::classic(), new Grouped);
  line(std::format(loc, "{:L} {:L} {:L} {:L} {} {:Lx}", 123, 123456789, 1234567.25, true, 1234567, 0xfffffff));
  line(std::format(loc, "{:015L} {:>12L}|", 1234567, 12345));
  line(std::format("{:L} {:L}", 1234567, 1.5));
  out.clear();
  std::format_to(std::back_inserter(out), loc, "{:L}", 5000);
  line(out);

  attempt("{}", 1);
  attempt("{} {}", 1);
  attempt("{", 1);
  attempt("}", 1);
  attempt("{:d}", "s");
  attempt("{:.2}", 5);
  attempt("{:c}", 100000);
  attempt("{:{}}", 1, -1);
  attempt("{:{}}", 1, "x");
  attempt("{0} {}", 1, 2);
  attempt("{} {0}", 1, 2);
  attempt("{:+}", "x");
  attempt("{:0}", "x");
  attempt("{:y}", 1.0);
  attempt("{:q}", Point{1, 2});
  attempt("{:99999999999}", 1);
  attempt("{:5", 1);
  attempt("{00}", 1);
  attempt("{x}", 1);

  int i = 5;
  double d = 2.5;
  auto args = std::make_format_args(i, d, ptr);
  std::format_args view = args;
  for (int k = 0; k < 4; k++)
    std::visit_format_arg(
        [](auto v) {
          if constexpr (std::is_same_v<decltype(v), int>)
            printf("int %d\n", v);
          else if constexpr (std::is_same_v<decltype(v), double>)
            printf("double %g\n", v);
          else if constexpr (std::is_same_v<decltype(v), const char*>)
            printf("text %s\n", v);
          else if constexpr (std::is_same_v<decltype(v), std::monostate>)
            printf("none\n");
        },
        view.get(k));
  static_assert(!std::is_default_constructible_v<std::formatter<std::vector<int>>>);
  static_assert(std::is_default_constructible_v<std::formatter<int, wchar_t>>);
}
