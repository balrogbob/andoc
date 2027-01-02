// Friends with a qualified name in parentheses, of the type of the class.
// flags: -std=c++20
#include <cstddef>
namespace k {
class P;
}
constexpr k::P operator""_kj(const char *s, size_t n);
constexpr int plain(int a);
namespace k {
class P {
  const char *c;
  size_t n;
  constexpr P(const char *c, size_t n) : c(c), n(n) {}
  friend constexpr P(::operator""_kj)(const char *str, size_t n);
  friend constexpr int(::plain)(int);
  static constexpr int z = 4;

public:
  constexpr size_t size() const { return n; }
};
} // namespace k
constexpr k::P operator""_kj(const char *s, size_t n) { return k::P(s, n); }
constexpr int plain(int a) { return k::P::z + a; }
int main() { return "abc"_kj.size() - 3 + plain(-4); }
