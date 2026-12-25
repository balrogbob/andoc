// std: c++20
// needs: concepts
#include <compare>
#include <cstdio>
#include <limits>
#include <string>

template<class O> int num(O o) { return o < 0 ? -1 : o > 0 ? 1 : o == 0 ? 0 : 2; }
#define P(x) std::printf("%s = %d\n", #x, num(x))
#define S(...) static_assert(__VA_ARGS__)

struct Plain { int a; double d; auto operator<=>(const Plain&) const = default; };
struct Old { int a; bool operator==(const Old& o) const { return a == o.a; } bool operator<(const Old& o) const { return a < o.a; } };
namespace N {
struct Adl { int a; };
std::strong_ordering strong_order(const Adl& x, const Adl& y) { return y.a <=> x.a; }
struct W { int a; friend std::weak_ordering weak_order(W x, W y) { return x.a / 10 <=> y.a / 10; } };
}
struct None {};

S(std::is_same_v<std::common_comparison_category_t<>, std::strong_ordering>);
S(std::is_same_v<std::common_comparison_category_t<std::strong_ordering, std::weak_ordering>, std::weak_ordering>);
S(std::is_same_v<std::common_comparison_category_t<std::partial_ordering, std::weak_ordering>, std::partial_ordering>);
S(std::is_same_v<std::common_comparison_category_t<std::partial_ordering, int>, void>);
S(std::three_way_comparable<int> && std::three_way_comparable<int, std::strong_ordering>);
S(std::three_way_comparable<double> && !std::three_way_comparable<double, std::weak_ordering>);
S(!std::three_way_comparable<None> && !std::three_way_comparable<Old> && std::three_way_comparable<Plain>);
S(std::three_way_comparable_with<int, long> && std::three_way_comparable_with<int, double> && !std::three_way_comparable_with<int, None>);
S(std::is_same_v<std::compare_three_way_result_t<int>, std::strong_ordering>);
S(std::is_same_v<std::compare_three_way_result_t<int, double>, std::partial_ordering>);
S(std::is_same_v<std::compare_three_way_result_t<Plain>, std::partial_ordering>);
S(std::is_convertible_v<std::strong_ordering, std::partial_ordering> && !std::is_convertible_v<std::partial_ordering, std::weak_ordering>);
S(!std::is_invocable_v<decltype(std::strong_order), Old, Old> && !std::is_invocable_v<decltype(std::strong_order), int, long>);
S(std::is_eq(std::strong_ordering::equal) && std::is_neq(std::partial_ordering::unordered) && !std::is_lteq(std::partial_ordering::unordered));
S(std::strong_order(-0.0, 0.0) < 0 && std::weak_order(-0.0, 0.0) == 0);

int main() {
  const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
  P(std::compare_three_way()(1, 2L)); P(std::compare_three_way()(2.0, 1)); P(std::compare_three_way()(nan, 1));
  P(std::strong_order(1, 2)); P(std::strong_order(nan, inf)); P(std::strong_order(-nan, -inf)); P(std::strong_order(-1.0, -2.0));
  P(std::strong_order(1.5f, 1.25f)); P(std::strong_order(-0.0L, 0.0L)); P(std::strong_order(3.0L, 2.0L));
  P(std::weak_order(nan, inf)); P(std::weak_order(-nan, -inf)); P(std::weak_order(nan, nan)); P(std::weak_order(1.0, 3.0));
  P(std::partial_order(nan, 1.0)); P(std::partial_order(1, 1)); P(std::partial_order(Plain{1, 2}, Plain{1, 1}));
  P(std::strong_order(N::Adl{1}, N::Adl{2})); P(std::weak_order(N::Adl{1}, N::Adl{2})); P(std::partial_order(N::Adl{1}, N::Adl{2}));
  P(std::weak_order(N::W{11}, N::W{12})); P(std::partial_order(N::W{11}, N::W{22}));
  P(std::compare_strong_order_fallback(Old{1}, Old{2})); P(std::compare_weak_order_fallback(Old{2}, Old{2}));
  P(std::compare_partial_order_fallback(Old{3}, Old{2})); P(std::compare_partial_order_fallback(nan, 2.0));
  std::partial_ordering o = std::strong_ordering::less; P(o); P(0 <=> o); P(0 <=> std::weak_ordering::greater);
  int a[3]; P(std::compare_three_way()(&a[0], &a[2]));
}
