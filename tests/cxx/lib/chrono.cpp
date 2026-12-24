// <chrono> and <random>. The distributions' numbers are each library's own, so
// only their statistics are checked.
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <random>
#include <ratio>
#include <thread>
#include <vector>
#include <test.h>

namespace ch = std::chrono;
using namespace std::chrono_literals;

static_assert(ch::seconds(1) == ch::milliseconds(1000) && 1h > 59min && 1us < 1ms);
static_assert(ch::duration_cast<ch::seconds>(3500ms).count() == 3);
static_assert(ch::floor<ch::seconds>(-1500ms).count() == -2);
static_assert(ch::ceil<ch::seconds>(-1500ms).count() == -1);
static_assert(ch::round<ch::seconds>(2500ms).count() == 2);
static_assert(ch::round<ch::seconds>(3500ms).count() == 4);
static_assert(ch::round<ch::seconds>(-2501ms).count() == -3);
static_assert(ch::abs(-5ms) == 5ms && (1h + 1min).count() == 61);
static_assert(std::is_same_v<decltype(1s + 1ms), ch::milliseconds>);
static_assert(!std::is_convertible_v<ch::milliseconds, ch::seconds>);
static_assert(std::is_convertible_v<ch::seconds, ch::milliseconds>);
static_assert(!std::is_constructible_v<ch::seconds, double>);
static_assert((10s / 3s) == 3 && (10s % 3s) == 1s && (10s * 3).count() == 30);

static void chrono() {
  ch::duration<double> d = 1500ms;
  CHECK((d.count() == 1.5 && ch::duration<double, std::milli>(d).count() == 1500));
  auto t = ch::steady_clock::now();
  std::this_thread::sleep_for(3ms);
  CHECK(ch::steady_clock::now() - t >= 3ms);
  std::this_thread::sleep_until(t + 6ms);
  CHECK(ch::steady_clock::now() >= t + 6ms);
  auto s = ch::system_clock::now();
  CHECK(ch::system_clock::to_time_t(s) > 1700000000);
  CHECK((ch::system_clock::from_time_t(100).time_since_epoch() == 100s));
  auto p = ch::time_point_cast<ch::seconds>(s);
  CHECK(p <= s && s - p < 1s && ch::floor<ch::seconds>(s) == p);
  ch::time_point<ch::steady_clock, ch::seconds> z(5s);
  z += 2s;
  CHECK((z - 1s).time_since_epoch().count() == 6 && z > decltype(z)(1s));
}

template<class G> static void engine(G g) {
  unsigned long long h = 0;
  for (int i = 0; i < 3000; i++)
    h = h * 31 + g();
  G copy = g;
  CHECK(copy == g);
  copy.discard(10);
  CHECK(copy != g);
  for (int i = 0; i < 10; i++)
    g();
  CHECK(copy == g);
  std::printf("%llu %llu\n", h, (unsigned long long)g());
}
template<class G> static void seeded() {
  engine(G());
  engine(G(12345));
  std::seed_seq q{1, 2, 3, 4};
  engine(G(q));
}

template<class D> static void stats(const char* name, D d, double mean, double var) {
  std::mt19937_64 g(7);
  const int n = 60000;
  double sum = 0, sq = 0;
  for (int i = 0; i < n; i++) {
    double x = static_cast<double>(d(g));
    CHECK(x >= static_cast<double>(d.min()) && x <= static_cast<double>(d.max()));
    sum += x;
    sq += x * x;
  }
  double m = sum / n, v = sq / n - m * m;
  if (std::fabs(m - mean) > 5 * std::sqrt(var / n) + 1e-9 ||
      std::fabs(v - var) > 0.1 * var + 1e-9) {
    std::printf("%s: mean %g (%g), variance %g (%g)\n", name, m, mean, v, var);
    std::abort();
  }
}

static void randoms() {
  seeded<std::minstd_rand0>();
  seeded<std::minstd_rand>();
  seeded<std::mt19937>();
  seeded<std::mt19937_64>();
  seeded<std::ranlux24_base>();
  seeded<std::ranlux48_base>();
  seeded<std::ranlux24>();
  seeded<std::ranlux48>();
  seeded<std::knuth_b>();
  seeded<std::independent_bits_engine<std::mt19937, 64, unsigned long long>>();
  seeded<std::independent_bits_engine<std::minstd_rand, 20, unsigned>>();
  std::mt19937 m;
  m.discard(9999);
  CHECK(m() == 4123659995u);
  std::mt19937_64 m64;
  m64.discard(9999);
  CHECK(m64() == 9981545732273789042ull);
  std::seed_seq q{5, 6};
  std::vector<unsigned> words(100);
  q.generate(words.begin(), words.end());
  unsigned long long h = 0;
  for (unsigned w : words)
    h = h * 131 + w;
  std::printf("%llu %zu\n", h, q.size());
  std::mt19937 g(1);
  double a = std::generate_canonical<double, 53>(g);
  float b = std::generate_canonical<float, 24>(g);
  std::printf("%.17g %.9g\n", a, b);

  std::uniform_int_distribution<int> die(1, 6);
  int seen[7] = {};
  for (int i = 0; i < 600; i++)
    seen[die(g)]++;
  for (int i = 1; i <= 6; i++)
    CHECK(seen[i] > 50);
  std::uniform_int_distribution<long long> wide(LLONG_MIN, LLONG_MAX);
  CHECK(wide(g) != wide(g));
  std::random_device rd;
  CHECK(rd() != rd() || rd() != rd());

  stats("uniform_int", std::uniform_int_distribution<>(-3, 10), 3.5, (14 * 14 - 1) / 12.0);
  stats("uniform_real", std::uniform_real_distribution<>(2, 6), 4, 16 / 12.0);
  stats("bernoulli", std::bernoulli_distribution(0.3), 0.3, 0.21);
  stats("binomial", std::binomial_distribution<>(20, 0.3), 6, 4.2);
  stats("binomial large", std::binomial_distribution<>(5000, 0.7), 3500, 1050);
  stats("geometric", std::geometric_distribution<>(0.25), 3, 12);
  stats("negative_binomial", std::negative_binomial_distribution<>(4, 0.4), 6, 15);
  stats("poisson small", std::poisson_distribution<>(3.5), 3.5, 3.5);
  stats("poisson large", std::poisson_distribution<>(500), 500, 500);
  stats("exponential", std::exponential_distribution<>(2), 0.5, 0.25);
  stats("gamma", std::gamma_distribution<>(3, 2), 6, 12);
  stats("gamma small", std::gamma_distribution<>(0.4, 1), 0.4, 0.4);
  stats("weibull", std::weibull_distribution<>(2, 1), 0.8862269, 1 - 0.8862269 * 0.8862269);
  stats("extreme", std::extreme_value_distribution<>(0, 1), 0.5772157, 1.644934);
  stats("normal", std::normal_distribution<>(5, 2), 5, 4);
  stats("lognormal", std::lognormal_distribution<>(0, 0.5), 1.1331485, 0.3646959);
  stats("chi_squared", std::chi_squared_distribution<>(4), 4, 8);
  stats("fisher", std::fisher_f_distribution<>(10, 40), 1.0526316, 0.2899);
  stats("student", std::student_t_distribution<>(12), 0, 1.2);
  stats("discrete", std::discrete_distribution<>{1, 0, 3}, 1.5, 0.75);
  std::vector<double> bounds{0, 1, 3}, weights{1, 1};
  stats("constant", std::piecewise_constant_distribution<>(bounds.begin(), bounds.end(),
                                                           weights.begin()),
        0.5 * 0.5 + 0.5 * 2, 0.5 * (1 / 3.0) + 0.5 * (13 / 3.0) - 1.25 * 1.25);
  std::vector<double> ramp{0, 1};
  stats("linear", std::piecewise_linear_distribution<>(ramp.begin(), ramp.end(), ramp.begin()),
        2 / 3.0, 1 / 18.0);
  std::cauchy_distribution<> c;
  CHECK(std::isfinite(c(g)));
  std::discrete_distribution<> dd{1, 3};
  CHECK(dd.probabilities()[1] == 0.75 && dd.max() == 1);
}

int main() {
  chrono();
  randoms();
}
