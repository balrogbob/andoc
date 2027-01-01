// 128-bit integers and square roots in constant expressions.
// native: skip printf writes %a otherwise
extern "C" int printf(const char *, ...);
#define P(e) { constexpr auto c = e; auto r = e; printf("%d\n", c == r); }
extern "C" double sqrt(double);
#define X(v) { constexpr double c = __builtin_sqrt(v); volatile double r = v; printf("%d %a\n", c == __builtin_sqrt(r), c); }
void roots() { X(2.0) X(3.0) X(0.0) X(1e300) X(4.9e-324) X(1.7976931348623157e308) X(0.1) X(12345.678) X(4.0) X(1e22) X(0.9999999999999999) X(1.0000000000000002) X(1e-310) X(7.0) X(2.0000000000000004)}
int main() { roots(); P((double)((__int128)1 << 100)) P((float)-((__int128)12345678901234567 * 98765432109)) P((long long)((__int128)1e20 >> 10)) P((long long)((__int128)-1.5e25 >> 60)) P((double)(unsigned __int128)-1) P((long long)((unsigned __int128)3e38 >> 70))}
constexpr __int128 big = (__int128)1 << 126;
static_assert(big + (big - 1) > 0 && -big - big < 0 && (big * -2) / 1 == -big - big && big * 1 == big && -big * 2 < 0);
