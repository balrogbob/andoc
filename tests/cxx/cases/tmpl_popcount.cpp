template <class T> constexpr int cz(T x) {
  int n = 0;
  while (x) {
    x &= x - 1;
    n++;
  }
  return n;
}
static_assert(cz(0xf0u) == 4 && cz((unsigned char)1) == 1);
constexpr int f(int x) {
  x += 2;
  x++;
  return x;
}
static_assert(f(1) == 4);
int main() {}
