// Tuples from braced lists with braced lists in them; <limits> from <cmath>.
#include <tuple>
#include <cstdio>
#include <cmath>
static_assert(std::numeric_limits<double>::digits10 == 15);
struct r { int e; unsigned long n; };
int main() { std::tuple<const char *, r, unsigned long> v = {"u", {1, 4}, 3}; printf("%s %d %lu %lu\n", std::get<0>(v), std::get<1>(v).e, std::get<1>(v).n, std::get<2>(v));
 std::tuple<int, r> w{1, {2, 3}}; std::tuple<r> z({4, 5}); std::pair<int, r> q{1, {2, 3}}; printf("%d %d %d\n", std::get<1>(w).e, std::get<0>(z).e, q.second.e); }
