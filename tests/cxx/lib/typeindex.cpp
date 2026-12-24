// <typeindex>.
#include <iostream>
#include <map>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>
#include <test.h>

int main() {
  std::type_index i(typeid(int)), d(typeid(double));
  CHECK(i == std::type_index(typeid(int)) && i != d);
  CHECK((i < d) != (d < i) && (i <= i) && (i >= i) && !(i > i));
  CHECK(i.hash_code() == typeid(int).hash_code());
  std::map<std::type_index, int> m{{i, 1}, {d, 2}};
  std::unordered_map<std::type_index, int> u{{i, 3}, {d, 4}};
  std::cout << m.at(typeid(int)) << u.at(typeid(double)) << ' ' << i.name() << '\n';
}
