// A table of pointers to members, and std::apply on it.
// flags: -std=c++20
#include <cstdio>
#include <optional>
#include <string>
#include <tuple>
template <class O, class T, size_t N = 0> struct Field {
  const char *name;
  T O::*member;
};
struct O {
  size_t n;
  std::string s;
  static constexpr std::tuple FIELDS{Field<O, size_t>{"n", &O::n}, Field<O, std::string>{"s", &O::s}};
};
struct O1 {
  size_t n;
  static constexpr std::tuple FIELDS{Field<O1, size_t>{"n1", &O1::n}};
};
template <class Opt> std::string check(const Opt &o) {
  std::string msg;
  auto invalid = [&]<class T, size_t N>(const Field<Opt, T, N> &f) {
    if constexpr (std::is_same_v<T, size_t>) {
      if (o.*f.member > 3) {
        msg += f.name;
        return true;
      }
      return false;
    } else {
      const auto &v = o.*f.member;
      if (v.empty()) {
        msg = f.name;
        return true;
      }
      return false;
    }
  };
  std::apply([&](const auto &...field) { (invalid(field) || ...); }, Opt::FIELDS);
  return msg;
}
int main() {
  puts(check(O{2, ""}).c_str());
  puts(check(O{5, "x"}).c_str());
  puts(check(O1{9}).c_str());
}
