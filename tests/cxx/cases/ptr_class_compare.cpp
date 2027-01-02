// Comparisons of a class that converts to bool and to a pointer.
// flags: -std=c++20
template <class T> struct P {
  T *p;
  operator bool() const { return p; }
  operator T *() const { return p; }
  bool operator!() const { return !p; }
};
int main() {
  int i;
  P<int> p{&i};
  const P<int> &c = p;
  int *q = &i;
  return !(q == p) || q != p || c == nullptr || p == nullptr;
}
