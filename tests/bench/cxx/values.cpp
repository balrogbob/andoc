// Small value classes with operators.
#include <cmath>
#include <complex>
#include <cstdio>
struct V3 {
  double x, y, z;
  V3(double x = 0, double y = 0, double z = 0) : x(x), y(y), z(z) {}
  V3 operator+(const V3 &o) const { return V3(x + o.x, y + o.y, z + o.z); }
  V3 operator-(const V3 &o) const { return V3(x - o.x, y - o.y, z - o.z); }
  V3 operator*(double k) const { return V3(x * k, y * k, z * k); }
  V3 &operator+=(const V3 &o) { return *this = *this + o; }
  double dot(const V3 &o) const { return x * o.x + y * o.y + z * o.z; }
  V3 unit() const { return *this * (1 / std::sqrt(dot(*this))); }
};
struct Ray { V3 o, d; V3 at(double t) const { return o + d * t; } };
struct V2f { float x, y; };
inline V2f operator+(V2f a, V2f b) { return V2f{a.x + b.x, a.y + b.y}; }
inline V2f operator*(V2f a, float k) { return V2f{a.x * k, a.y * k}; }
struct Fix { int v; };
inline Fix operator*(Fix a, Fix b) { return Fix{(int)((long)a.v * b.v >> 16)}; }
inline Fix operator+(Fix a, Fix b) { return Fix{a.v + b.v}; }
__attribute__((noinline)) double hit(const Ray &r, const V3 &c, double rad) {
  V3 oc = r.o - c;
  double a = r.d.dot(r.d), b = oc.dot(r.d), q = oc.dot(oc) - rad * rad;
  double d = b * b - a * q;
  if (d < 0) return -1;
  double t = (-b - std::sqrt(d)) / a;
  V3 n = (r.at(t) - c).unit();
  return n.x + n.y * 2 + n.z * 3;
}
__attribute__((noinline)) int mandel(double re, double im) {
  std::complex<double> c(re, im), z;
  int n = 0;
  while (n < 200 && std::norm(z) < 4) { z = z * z + c; n++; }
  return n;
}
int main() {
  double s = 0;
  for (int i = 0; i < 5000000; i++) {
    Ray r{V3(0, 0, -5), V3((i % 100) * 0.01, 0.2, 1)};
    s += hit(r, V3(0.1, 0.2, 3), 1.5);
  }
  V3 p, v(1, 2, 3);
  for (int i = 0; i < 20000000; i++) { p += v * 0.001; v = v - p * 0.0001; }
  long n = 0;
  for (int y = 0; y < 200; y++) for (int x = 0; x < 200; x++) n += mandel(x / 100.0 - 1.5, y / 100.0 - 1);
  V2f a{1, 2}, b{0.5f, 0.25f};
  for (int i = 0; i < 20000000; i++) { a = a * 0.5f + b; b = b + a * 0.0001f; }
  Fix f{3 << 15}, g{1000};
  for (int i = 0; i < 50000000; i++) f = f * Fix{65000} + g;
  printf("%.6g %.6g %ld %.6g %d\n", s, p.dot(v), n, a.x + b.y, f.v);
}
