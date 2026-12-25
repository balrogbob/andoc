// Virtual calls, casts, and small overriders.
#include <cstdio>
#include <memory>
#include <vector>
struct Shape {
  virtual ~Shape() {}
  virtual double area() const = 0;
  virtual int kind() const { return 0; }
  int id = 0;
};
struct Sq : Shape { double a; Sq(double a) : a(a) {} double area() const override { return a * a; } int kind() const override { return 1; } };
struct Ci : Shape { double r; Ci(double r) : r(r) {} double area() const override { return 3.0 * r * r; } };
struct Tr final : Shape { double b, h; Tr(double b, double h) : b(b), h(h) {} double area() const override { return 0.5 * b * h; } int kind() const override { return 2; } };
__attribute__((noinline)) double sum(const std::vector<std::unique_ptr<Shape>> &v) {
  double s = 0;
  for (auto &p : v) s += p->area() + p->kind();
  return s;
}
int main() {
  std::vector<std::unique_ptr<Shape>> v;
  for (int i = 0; i < 3000; i++)
    switch (i * 7 % 3) {
    case 0: v.push_back(std::make_unique<Sq>(i)); break;
    case 1: v.push_back(std::make_unique<Ci>(i)); break;
    default: v.push_back(std::make_unique<Tr>(i, 2));
    }
  double s = 0;
  for (int k = 0; k < 20000; k++) s += sum(v);
  long n = 0;
  for (int k = 0; k < 200; k++) for (auto &p : v) if (dynamic_cast<Tr *>(p.get())) n++;
  printf("%.0f %ld\n", s, n);
}
