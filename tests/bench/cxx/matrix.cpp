#include <cstdio>
#include <vector>
template<class T> class Matrix {
  size_t r_, c_;
  std::vector<T> d_;
public:
  Matrix(size_t r, size_t c) : r_(r), c_(c), d_(r * c) {}
  size_t rows() const { return r_; }
  size_t cols() const { return c_; }
  T &operator()(size_t i, size_t j) { return d_[i * c_ + j]; }
  const T &operator()(size_t i, size_t j) const { return d_[i * c_ + j]; }
};
template<class T> __attribute__((noinline)) Matrix<T> operator*(const Matrix<T> &a, const Matrix<T> &b) {
  Matrix<T> m(a.rows(), b.cols());
  for (size_t i = 0; i < a.rows(); i++)
    for (size_t j = 0; j < b.cols(); j++) {
      T s = 0;
      for (size_t k = 0; k < a.cols(); k++) s += a(i, k) * b(k, j);
      m(i, j) = s;
    }
  return m;
}
template<class T, int N> struct Mat {
  T a[N][N];
  static Mat id() { Mat m; for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) m.a[i][j] = i == j; return m; }
  Mat operator*(const Mat &o) const {
    Mat m;
    for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) { T s = 0; for (int k = 0; k < N; k++) s += a[i][k] * o.a[k][j]; m.a[i][j] = s; }
    return m;
  }
};
int main() {
  Matrix<double> a(200, 200), b(200, 200);
  for (int i = 0; i < 200; i++) for (int j = 0; j < 200; j++) { a(i, j) = i + j; b(i, j) = i == j ? 0.5 : 0.001; }
  for (int k = 0; k < 20; k++) a = a * b;
  Mat<double, 4> m = Mat<double, 4>::id(), r = m;
  for (int i = 0; i < 4; i++) r.a[i][(i + 1) & 3] = 0.01;
  for (int i = 0; i < 2000000; i++) { m = m * r; if (m.a[0][0] > 1e100) m = Mat<double, 4>::id(); }
  printf("%.6g %.6g\n", a(3, 5), m.a[1][2]);
}
