// <numeric>, <ratio>, <bit> and <version>.
// std: c++20
#include <bit>
#include <cstdint>
#include <numeric>
#include <ratio>
#include <version>
#include <functional>
#include <test.h>

static constexpr int ca[4] = {1, 2, 3, 4};
static_assert(std::accumulate(ca, ca + 4, 0) == 10);
static_assert(std::gcd(12, -18) == 6 && std::lcm(4u, 6) == 12);
static_assert(std::popcount(0xf0u) == 4 && std::countl_zero(std::uint8_t(1)) == 7);
static_assert(std::countr_zero(8ull) == 3 && std::countr_zero(0u) == 32);
static_assert(std::bit_width(5u) == 3 && std::bit_ceil(5u) == 8 && std::bit_floor(5u) == 4);
static_assert(std::has_single_bit(64u) && !std::has_single_bit(0u));
static_assert(std::rotl(std::uint8_t(0x81), 1) == 3 && std::rotr(1u, 1) == 0x80000000u);
static_assert(std::rotl(1u, -1) == 0x80000000u && std::countr_one(7u) == 3);
static_assert(std::bit_cast<std::uint32_t>(1.0f) == 0x3f800000u);
static_assert(std::endian::native == std::endian::little);

using third = std::ratio<2, 6>;
static_assert(third::num == 1 && third::den == 3);
static_assert(std::ratio_add<third, std::ratio<1, 6>>::den == 2);
static_assert(std::ratio_subtract<third, third>::num == 0);
static_assert(std::ratio_multiply<std::ratio<3, 4>, std::ratio<2, 9>>::den == 6);
static_assert(std::ratio_divide<std::kilo, std::milli>::num == 1000000);
static_assert(std::ratio_less_v<std::nano, std::micro> && std::ratio_equal_v<third, third>);
static_assert(std::ratio<1, -2>::num == -1);
#ifndef __cpp_lib_bit_cast
#error "no feature macro"
#endif

static void print(const int* a, int n) {
  for (int i = 0; i < n; i++)
    std::printf("%d ", a[i]);
  std::printf("\n");
}

int main() {
  int a[5] = {1, 2, 3, 4, 5}, b[5];
  std::printf("%d %d %d %d\n", std::accumulate(a, a + 5, 1, std::multiplies<>()),
              std::reduce(a, a + 5), std::inner_product(a, a + 5, a, 0),
              std::transform_reduce(a, a + 5, 0, std::plus<>(), [](int x) { return x * x; }));
  std::printf("%d\n", std::transform_reduce(a, a + 5, a, 0));
  std::partial_sum(a, a + 5, b);
  print(b, 5);
  std::inclusive_scan(a, a + 5, b, std::plus<>(), 100);
  print(b, 5);
  std::exclusive_scan(a, a + 5, b, 0);
  print(b, 5);
  std::transform_inclusive_scan(a, a + 5, b, std::plus<>(), [](int x) { return -x; });
  print(b, 5);
  std::transform_exclusive_scan(a, a + 5, b, 1, std::plus<>(), [](int x) { return x * 2; });
  print(b, 5);
  std::adjacent_difference(a, a + 5, b);
  print(b, 5);
  std::iota(b, b + 5, 7);
  print(b, 5);
  CHECK(std::midpoint(1, 4) == 2 && std::midpoint(4, 1) == 3 && std::midpoint(1.0, 2.0) == 1.5);
  std::printf("numeric ok\n");
}
