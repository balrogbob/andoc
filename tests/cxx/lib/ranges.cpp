// The concepts of iterators and ranges, and the access to ranges.
// std: c++20
// needs: concepts
#include <array>
#include <forward_list>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <test.h>
#include <unordered_map>
#include <vector>

namespace r = std::ranges;
template<class T> constexpr int level() {
  if constexpr (std::contiguous_iterator<T>) return 5;
  else if constexpr (std::random_access_iterator<T>) return 4;
  else if constexpr (std::bidirectional_iterator<T>) return 3;
  else if constexpr (std::forward_iterator<T>) return 2;
  else if constexpr (std::input_iterator<T>) return 1;
  else return 0;
}
static_assert(level<int*>() == 5 && level<const int*>() == 5 && level<int* const>() == 0);
static_assert(level<std::vector<int>::iterator>() == 5 && level<std::string::const_iterator>() == 5);
static_assert(level<std::list<int>::iterator>() == 3 && level<std::map<int, int>::iterator>() == 3);
static_assert(level<std::forward_list<int>::iterator>() == 2 && level<std::vector<bool>::iterator>() == 4);
static_assert(level<std::istream_iterator<int>>() == 1 && level<int>() == 0 && level<void*>() == 0);
static_assert(level<std::reverse_iterator<int*>>() == 4);
static_assert(std::output_iterator<int*, int> && !std::output_iterator<const int*, int>);
static_assert(std::output_iterator<std::back_insert_iterator<std::vector<int>>, int>);
static_assert(std::is_same_v<std::iter_value_t<const int*>, int> && std::is_same_v<std::iter_reference_t<int*>, int&>);
static_assert(std::is_same_v<std::iter_rvalue_reference_t<int*>, int&&>);
static_assert(std::is_same_v<std::iter_difference_t<std::list<int>::iterator>, std::ptrdiff_t>);
static_assert(std::is_same_v<std::iter_value_t<std::unique_ptr<int>>, int> && std::indirectly_readable<std::unique_ptr<int>>);
static_assert(std::sized_sentinel_for<int*, int*> && !std::sized_sentinel_for<std::list<int>::iterator, std::list<int>::iterator>);

static_assert(r::range<int[3]> && !r::range<int> && !r::range<int[]> && r::range<const std::string&>);
static_assert(r::contiguous_range<std::vector<int>> && r::contiguous_range<std::array<int, 3>>);
static_assert(r::contiguous_range<std::string_view> && !r::contiguous_range<std::vector<bool>>);
static_assert(r::bidirectional_range<std::set<int>> && !r::random_access_range<std::set<int>>);
static_assert(r::sized_range<std::list<int>> && !r::sized_range<std::forward_list<int>>);
static_assert(r::forward_range<std::unordered_map<int, int>> && r::common_range<std::list<int>>);
static_assert(r::view<std::span<int>> && r::view<std::string_view> && !r::view<std::string>);
static_assert(r::borrowed_range<std::string_view> && r::borrowed_range<std::string&> && !r::borrowed_range<std::string>);
static_assert(r::viewable_range<std::vector<int>&> && r::viewable_range<std::string_view>);
static_assert(std::is_same_v<r::range_value_t<std::map<int, char>>, std::pair<const int, char>>);
static_assert(std::is_same_v<r::range_reference_t<const std::vector<int>>, const int&>);
static_assert(r::output_range<std::vector<int>&, int> && !r::output_range<const std::vector<int>&, int>);

// A range of its own: free functions, an end of another type.
namespace own {
struct Until { char stop; };
struct Text { const char* s; };
struct It {
  using difference_type = std::ptrdiff_t;
  using value_type = char;
  const char* p = nullptr;
  constexpr const char& operator*() const { return *p; }
  constexpr It& operator++() { ++p; return *this; }
  constexpr It operator++(int) { It i = *this; ++p; return i; }
  bool operator==(const It&) const = default;
  constexpr bool operator==(Until u) const { return *p == u.stop; }
};
constexpr It begin(Text t) { return {t.s}; }
constexpr Until end(Text) { return {'.'}; }
struct Count : r::view_interface<Count> {
  int n = 0;
  constexpr Count(int n) : n(n) {}
  constexpr const int* begin() const { return digits; }
  constexpr const int* end() const { return digits + n; }
  static constexpr int digits[5] = {5, 4, 3, 2, 1};
};
struct Marked { int x[2]; int* begin() { return x; } int* end() { return x + 2; } };
}
template<> inline constexpr bool std::ranges::enable_view<own::Marked> = true;
static_assert(std::forward_iterator<own::It> && std::sentinel_for<own::Until, own::It>);
static_assert(r::forward_range<own::Text> && !r::common_range<own::Text> && !r::sized_range<own::Text>);
static_assert(r::view<own::Count> && r::view<own::Marked> && !r::view<own::Text>);
static_assert(own::Count(3).size() == 3 && own::Count(2).back() == 4 && own::Count(0).empty() && own::Count(1)[0] == 5);

template<r::range R> auto total(R&& range) {
  r::range_value_t<R> sum{};
  for (auto i = r::begin(range); i != r::end(range); ++i)
    sum += *i;
  return sum;
}
template<class T> const char* shape(T&&) { return "value"; }
template<r::range T> const char* shape(T&&) { return "range"; }
template<r::contiguous_range T> requires r::sized_range<T> const char* shape(T&&) { return "array"; }

int main() {
  std::vector<int> v{1, 2, 3};
  int a[] = {4, 5, 6, 7};
  std::list<double> l{0.5, 0.25};
  std::printf("%d %d %g\n", total(v), total(a), total(l));
  std::printf("%s %s %s\n", shape(v), shape(l), shape(5));
  CHECK(r::size(a) == 4 && r::ssize(v) == 3 && r::data(v) == v.data() && !r::empty(l));
  CHECK(r::empty(std::string_view()) && *r::cbegin(v) == 1 && r::cend(a) == a + 4);
  own::Text t{"abc."};
  int n = 0;
  for (auto i = r::begin(t); i != r::end(t); ++i)
    n = n * 10 + (*i - 'a');
  CHECK(n == 12 && !r::empty(t));
  own::Count c(4);
  CHECK(c && c.front() == 5 && c.data()[1] == 4 && total(c) == 14);
  std::ranges::subrange s(l.begin(), l.end());
  CHECK(total(s) == 0.75 && !s.empty() && s.next().front() == 0.25);
  r::subrange w(v);
  auto [first, last] = w;
  CHECK(w.size() == 3 && last - first == 3 && w[1] == 2);
  std::string x = "moved";
  std::string* p = &x;
  std::string y = r::iter_move(p);
  CHECK(y == "moved");
  std::printf("ranges ok\n");
}
