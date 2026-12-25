#include <utility>
struct Explicit {
  explicit Explicit(int) {}
};
static_assert(!std::is_convertible_v<std::pair<int, int>, std::pair<Explicit, int>>);
static_assert(std::is_constructible_v<std::pair<Explicit, int>, std::pair<int, int>>);
int main() {}
