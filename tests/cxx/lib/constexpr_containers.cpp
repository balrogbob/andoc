// std::string and std::vector in constant expressions.
// std: c++20
// needs: concepts
// needs: andoc++
#include <algorithm>
#include <complex>
#include <cstdio>
#include <numeric>
#include <string>
#include <vector>

constexpr int sum(int n) { std::vector<int> v; for (int i = 0; i < n; i++) v.push_back(i); std::vector<int> w = v; w.insert(w.begin(), 100); w.erase(w.begin() + 1); w.insert(w.end(), {1, 2, 3}); w.resize(20); std::sort(w.begin(), w.end()); v = std::move(w); return std::accumulate(v.begin(), v.end(), 0); }
static_assert(sum(10) == 151);
constexpr bool nested() { std::vector<std::vector<int>> v(3, {1, 2}); v.emplace_back(4, 7); v.reserve(100); v.pop_back(); v.push_back({5}); auto c = v; return c == v && c.back()[0] == 5 && v.size() == 4 && !(v < c); }
static_assert(nested());
constexpr auto M = std::vector<std::complex<double>>{}.max_size();
constexpr std::size_t count() { std::vector<char> c(5, 'x'); return c.size() + c.capacity(); }
int arr[count()];
struct S { std::vector<int> v{1, 2, 3}; constexpr int total() const { int t = 0; for (int x : v) t += x; return t; } };
static_assert(S().total() == 6);
constexpr std::string rep(std::string_view s, int n) { std::string r; for (int i = 0; i < n; i++) r += s; return r; }
static_assert(rep("ab", 3) == "ababab");
static_assert(rep("abcdefgh", 30).size() == 240);
constexpr bool ops() { std::string s = "hello"; s.insert(0, "x"); s.append(" world, this is a long one indeed"); s.replace(1, 5, "HELLO!"); std::string t = s + "!" + s.substr(2, 3); s.insert(3, s); s.erase(0, 2); s.resize(5); s.shrink_to_fit(); t.pop_back(); return s == "ExHEL" && t.back() == 'L' && t.find("world") == 8 && s < t && t.starts_with("xH"); }
static_assert(ops());
constexpr std::string h = "short";
constexpr int words() { std::vector<std::string> v; v.push_back("one"); v.emplace_back("two and a rather long three here"); v.insert(v.begin(), std::string(40, 'x')); int n = 0; for (auto& s : v) n += s.size(); return n; }
static_assert(words() == 75);
constinit std::string g = "constinit";
static_assert(rep("xyz", 1)[1] == 'y' && std::string("abc") + 'd' == "abcd" && std::string(30, 'q').rfind('q') == 29);
int main() {
  printf("%d %zu %zu %d\n", sum(20), M, sizeof arr, nested());
  printf("%s %s %s\n", h.c_str(), g.c_str(), rep("xy", 20).c_str()); g += " and a long tail that goes on"; puts(g.c_str()); }
