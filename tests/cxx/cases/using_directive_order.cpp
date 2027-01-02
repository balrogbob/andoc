// Function bodies in front of a using-directive do not see its names.
// flags: -std=c++20
enum { OP_X = 3, Y };
struct S {
  int f() { return OP_X; }
  bool g(int);
};
namespace N {
enum { OP_X = 9, Z };
}
inline int h() { return OP_X; }
using namespace N;
bool S::g(int a) { return a == Z; }
int main() {
  S s;
  return s.f() - 3 + h() - 3 + !s.g(9 + 1);
}
