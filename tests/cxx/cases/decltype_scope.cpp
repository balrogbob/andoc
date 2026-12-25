struct X {
  static const int value = 3;
  typedef int type;
  template <class T> struct R {
    static const int v = sizeof(T);
  };
};
template <int I, class T> struct S {
  static const int v = I + sizeof(T);
};
int main() {
  X x;
  S<decltype(x)::value, decltype(x)::type> s;
  decltype(x)::type y = s.v;
  int a = decltype(x)::value + decltype(x)::R<int>::v;
  return y - 7 + a - 7;
}
