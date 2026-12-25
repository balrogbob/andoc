// <span>.
// std: c++20
// needs: concepts
#include <array>
#include <span>
#include <string>
#include <vector>
#include <test.h>

static constexpr int table[5] = {1, 2, 3, 4, 5};
constexpr int sum(std::span<const int> s) {
  int n = 0;
  for (int x : s)
    n += x;
  return n;
}
static_assert(sum(table) == 15);
static_assert(std::span(table).size() == 5 && std::span(table).extent == 5);
static_assert(sum(std::span(table).subspan<1, 2>()) == 5 && sum(std::span(table).last(2)) == 9);
static_assert(sizeof(std::span<int, 3>) == sizeof(int*));
static_assert(!std::is_convertible_v<std::vector<int>, std::span<int>>);
static_assert(std::is_convertible_v<std::vector<int>&, std::span<int>>);

int main() {
  std::vector<int> v{3, 4, 5};
  std::span<int> s = v;
  s[0] = 7;
  CHECK(v[0] == 7 && s.front() == 7 && s.back() == 5 && s.size_bytes() == 3 * sizeof(int));
  std::array<int, 4> a{1, 2, 3, 4};
  std::span fixed(a);
  CHECK(fixed.extent == 4 && sum(fixed) == 10 && *fixed.rbegin() == 4);
  CHECK(sum(fixed.first<2>()) == 3 && sum(fixed.subspan(2)) == 7 && sum(fixed.first(0)) == 0);
  std::string str = "abc";
  std::span<const char> chars = str;
  CHECK(chars.size() == 3 && std::as_bytes(chars).size() == 3);
  std::as_writable_bytes(s)[0] = std::byte{9};
  CHECK(v[0] == 9 && std::span<int>().empty() && sum(v) == 18);
  std::printf("span ok\n");
}
