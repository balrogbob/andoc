// std: c++20
// needs: concepts
// The iterators of vector and string are contiguous.
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
#include <test.h>

int main() {
  using It = std::vector<int>::iterator;
  static_assert(std::is_base_of_v<std::contiguous_iterator_tag, It::iterator_concept>);
  static_assert(std::is_same_v<decltype(std::to_address(std::string::const_iterator())),
                               const char*>);

  std::vector<int> v = {1, 2, 3, 4};
  CHECK(std::to_address(v.begin()) == v.data());
  CHECK(std::to_address(v.end()) == v.data() + 4);
  std::span s(v.begin(), v.end());
  static_assert(std::is_same_v<decltype(s), std::span<int>>);
  std::span<const int> c(v.cbegin() + 1, 2);
  CHECK(s.size() == 4 && c.size() == 2 && c[0] == 2);

  std::string t = "hello";
  std::string_view a(t.begin() + 1, t.end()), b(t.data(), t.data() + 2), e(t.data(), 0);
  CHECK(a == "ello" && b == "he" && e.empty());
  std::puts("ok");
}
