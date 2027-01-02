// Template arguments of an aggregate, in those of an array.
// flags: -std=c++20
#include <array>
enum class M { s, d };
template <class E> struct Sp {
  const char *name;
  E value;
};
inline constexpr std::array A{Sp{"static", M::s}, Sp{"dyn", M::d}};
int main() { return A[1].value != M::d; }
