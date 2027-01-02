// <source_location>, <numbers>, to_array and construct_at.
// std: c++20
// needs: concepts
#include <array>
#include <cstdio>
#include <memory>
#include <numbers>
#include <source_location>
#include <string>
#include <string_view>

static void log(const char *what, std::source_location l = std::source_location::current()) {
  std::string_view f = l.function_name();
  printf("%s: line %u, %s %s\n", what, l.line(), f.find("main") != f.npos ? "main" : "other",
         std::string_view(l.file_name()).ends_with("small20.cpp") ? "here" : "elsewhere");
}
struct Traced {
  int line;
  Traced(int, std::source_location l = std::source_location::current()) : line(l.line()) {}
};
static void helper() { log("helper"); }
template <class T> void tmpl(T) { log("template"); }

struct Point { int x, y; };
constexpr int built() {
  std::allocator<int> a;
  int *p = a.allocate(3);
  for (int i = 0; i < 3; i++)
    std::construct_at(p + i, i * 2);
  int s = p[0] + p[1] + p[2];
  std::destroy(p, p + 3);
  a.deallocate(p, 3);
  return s;
}
static_assert(built() == 6);
static_assert(std::numbers::pi_v<float> == 3.14159265f && std::numbers::e > 2.718 && std::numbers::phi < 1.62);

int main() {
  log("plain");
  helper();
  tmpl(1);
  Traced t = 4;
  Traced u(5);
  printf("%d %d\n", t.line, u.line);
  constexpr auto here = std::source_location::current();
  static_assert(here.line() == 45);
  std::source_location none;
  printf("%u [%s] [%s]\n", none.line(), none.file_name(), none.function_name());
  printf("%.17g %.17g %.17g %.9g\n", std::numbers::sqrt2, std::numbers::ln2, std::numbers::egamma,
         std::numbers::inv_sqrt3_v<float>);
  printf("%d\n", std::numbers::pi_v<long double> == 3.14159265358979323846264338327950288L);
  auto a = std::to_array({3, 1, 2});
  auto s = std::to_array("abc");
  auto m = std::to_array<std::unique_ptr<int>>({std::make_unique<int>(7), nullptr});
  static_assert(std::is_same_v<decltype(a), std::array<int, 3>> && std::is_same_v<decltype(s), std::array<char, 4>>);
  printf("%d %s %d %d\n", a[0] + a[2], s.data(), *m[0], m[1] == nullptr);
  alignas(std::string) char buf[sizeof(std::string)];
  auto *str = std::construct_at(reinterpret_cast<std::string *>(buf), 30, 'x');
  printf("%s\n", str->c_str());
  std::destroy_at(str);
  auto arr = std::make_shared<std::string[]>(3, "six");
  auto raw = std::make_shared_for_overwrite<int[]>(4);
  auto one = std::make_shared_for_overwrite<std::string>();
  auto five = std::make_shared<int[5]>();
  std::shared_ptr<int[5]> nine = std::make_shared<int[5]>(9);
  raw[3] = five[4] + nine[4];
  printf("%s %d %zu\n", arr[2].c_str(), raw[3], one->size());
  Point p{};
  std::construct_at(&p, Point{1, 2});
  printf("%d\n", p.x + p.y);
}
