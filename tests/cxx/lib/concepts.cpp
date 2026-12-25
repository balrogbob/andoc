// <concepts>.
// std: c++20
// needs: concepts
#include <concepts>
#include <functional>
#include <memory>
#include <string>
#include <test.h>
#include <vector>

struct B {};
struct D : B {};
struct P : private B {};
struct MovesOnly { MovesOnly(MovesOnly&&) = default; MovesOnly& operator=(MovesOnly&&) = default; };
struct NoDefault { NoDefault(int); };
struct Explicit { Explicit() = default; explicit Explicit(const Explicit&) = default; };
struct Pinned { Pinned() = default; Pinned(const Pinned&) = delete; };
namespace own {
struct S { int swaps = 0; };
constexpr void swap(S& a, S& b) { a.swaps++, b.swaps++; }
struct Hidden { friend bool operator==(const Hidden&, const Hidden&) = default; int n = 0; };
struct Odd { int n; void operator==(const Odd&) const; };
}

static_assert(std::same_as<int, int> && !std::same_as<int, const int>);
static_assert(std::derived_from<D, B> && !std::derived_from<P, B> && !std::derived_from<B, D>);
static_assert(std::derived_from<const B, B> && !std::derived_from<int, int>);
static_assert(std::convertible_to<int, double> && !std::convertible_to<int*, int>);
static_assert(std::convertible_to<const char*, std::string> && !std::convertible_to<void, int>);
static_assert(std::integral<char> && !std::integral<float> && !std::integral<int&>);
static_assert(std::signed_integral<int> && std::unsigned_integral<bool> && std::floating_point<double>);

template<class A, class C, class R> constexpr bool common = std::is_same_v<std::common_reference_t<A, C>, R>;
static_assert(common<int&, int&, int&> && common<int&, const int&, const int&>);
static_assert(common<int&, int&&, const int&> && common<int&&, int&&, int&&>);
static_assert(common<int, int&, int> && common<int&, long&, long> && common<D&, B&, B&>);
static_assert(common<const D&, B&&, const B&> && common<const int&, volatile int&, const volatile int&>);
static_assert(std::is_same_v<std::common_reference_t<int&, const int&, int&&>, const int&>);
static_assert(std::common_reference_with<std::string&, const char*>);
static_assert(!std::common_reference_with<int*, double>);
static_assert(std::common_with<int, double> && !std::common_with<int, std::string>);

static_assert(std::assignable_from<int&, int> && !std::assignable_from<int, int> &&
              !std::assignable_from<const int&, int> && std::assignable_from<std::string&, const char*>);
static_assert(std::destructible<int> && !std::destructible<void> && !std::destructible<int()>);
static_assert(std::constructible_from<std::string, int, char> && std::constructible_from<int&, int&>);
static_assert(std::default_initializable<int> && !std::default_initializable<NoDefault> &&
              !std::default_initializable<const int>);
static_assert(std::move_constructible<MovesOnly> && !std::copy_constructible<MovesOnly>);
static_assert(!std::copy_constructible<Explicit> && !std::move_constructible<Pinned>);
static_assert(std::swappable<int> && std::swappable<int[3]> && !std::swappable<const int> &&
              std::swappable<MovesOnly> && !std::swappable<Pinned>);
static_assert(std::swappable_with<int&, int&> && !std::swappable_with<int, int>);

static_assert(std::equality_comparable<int> && !std::equality_comparable<B> &&
              std::equality_comparable<own::Hidden> && !std::equality_comparable<own::Odd>);
static_assert(std::equality_comparable_with<int, long> && !std::equality_comparable_with<int, std::string>);
static_assert(std::equality_comparable_with<std::string, const char*>);
static_assert(std::totally_ordered<std::string> && !std::totally_ordered<own::Hidden>);
static_assert(std::totally_ordered_with<int, double>);

static_assert(std::movable<MovesOnly> && !std::copyable<MovesOnly> && std::movable<std::unique_ptr<int>>);
static_assert(std::semiregular<D> && !std::regular<D> && std::regular<std::vector<int>>);
static_assert(!std::semiregular<NoDefault> && !std::copyable<const int> && !std::movable<int&>);

using Less = std::less<>;
static_assert(std::invocable<Less, int, int> && !std::invocable<Less, int> && std::invocable<int B::*, B&>);
static_assert(std::predicate<Less, int, int> && std::strict_weak_order<Less, int, long>);
static_assert(!std::predicate<void (*)(int), int> && std::equivalence_relation<std::equal_to<>, int, int>);

template<class T> const char* kind(T) { return "any"; }
template<std::integral T> const char* kind(T) { return "integral"; }
template<std::signed_integral T> const char* kind(T) { return "signed"; }
int twice(std::integral auto x) { return 2 * x; }

int main() {
  std::printf("%s %s %s %d\n", kind(1.5), kind(2u), kind(3), twice(4));
  own::S a, b;
  std::ranges::swap(a, b);
  CHECK(a.swaps == 1 && b.swaps == 1);
  int x[2][2] = {{1, 2}, {3, 4}}, y[2][2] = {{5, 6}, {7, 8}};
  std::ranges::swap(x, y);
  CHECK(x[1][1] == 8 && y[0][0] == 1);
  std::string s = "left", t = "a right that is longer than the small string";
  std::ranges::swap(s, t);
  CHECK(t == "left" && s.size() == 44);
  std::printf("concepts ok\n");
}
