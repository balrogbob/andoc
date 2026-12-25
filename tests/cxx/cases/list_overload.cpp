// A braced list prefers std::initializer_list to other user conversions.
#include <vector>
#include <string_view>
#include <string>
#include <cstdio>
struct NF { int f; short a, b; };
struct FF { struct E {}; int k; NF n; FF(NF n) : k(1), n(n) {} };
void g(std::initializer_list<std::string>) { puts("il"); }
void g(std::vector<std::string>) { puts("vec"); }
void h(std::initializer_list<int>) { puts("ints"); }
void h(std::initializer_list<double>) { puts("doubles"); }
int main() {
  std::vector<std::string_view> v; v = {"base64"}; v = {"a", "b"};
  std::vector<FF> w; w = {{NF{1, 0, 0}}};
  g({"a"}); h({1}); h({1.5});
  printf("%zu %zu\n", v.size(), w.size());
}
