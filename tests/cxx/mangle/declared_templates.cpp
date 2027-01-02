// Templates whose definitions are in other files: the symbols must not be weak,
// or a missing definition would be a call of address 0.
template<class T> int f(T);
template<class T> struct S {
  S();
  ~S();
  int g();
  virtual int v();
  static int n;
};
template<class T> inline int h(T);
int use() {
  S<int> s;
  return f(1) + s.g() + s.v() + S<int>::n + h(2);
}
