#include <cstdio>
#include <iostream>
template <class T> class M;
template <class T> std::ostream &operator<<(std::ostream &, const M<T> &);
template <class T> class M {
  T v;
  template <class U> friend class M;
  friend std::ostream &operator<< <T>(std::ostream &, const M<T> &);
  template <class U> friend M<U> conv(const M<int> &);

public:
  M(T v) : v(v) {}
  template <class U> M(const M<U> &o) : v(o.v) {}
};
template <class T> std::ostream &operator<<(std::ostream &o, const M<T> &m) { return o << "M" << m.v; }
template <class U> M<U> conv(const M<int> &m) { return M<U>(m.v * 1.5); }
int main() {
  M<int> a(3);
  M<double> b = a;
  std::cout << a << b << conv<double>(a) << "\n";
}
