// The iterators of vector and string: found by unqualified calls, distinct from
// pointers, converting to const only.
#include <algorithm>
#include <iterator>
#include <numeric>
#include <string>
#include <type_traits>
#include <vector>
#include <test.h>

template<class I> const char* kind(I) { return "iterator"; }
template<class T> const char* kind(T*) { return "pointer"; }

int which(std::vector<int>::iterator) { return 1; }
int which(int*) { return 2; }
int which(std::string::iterator) { return 3; }
int which(char*) { return 4; }

int main() {
  std::vector<int> v = {5, 2, 8, 1, 9, 2};
  std::vector<int> w(v.size());
  // Found by the arguments.
  copy(v.begin(), v.end(), w.begin());
  sort(v.begin(), v.end());
  CHECK(v == (std::vector<int>{1, 2, 2, 5, 8, 9}));
  CHECK(find(v.begin(), v.end(), 5) - v.begin() == 3);
  CHECK(count(v.begin(), v.end(), 2) == 2);
  v.erase(remove_if(v.begin(), v.end(), [](int x) { return x % 2 == 0; }), v.end());
  CHECK(v == (std::vector<int>{1, 5, 9}));
  stable_sort(w.rbegin(), w.rend());
  CHECK(w.front() == 9 && w.back() == 1);
  nth_element(w.begin(), w.begin() + 2, w.end());
  CHECK(w[2] == 2);
  CHECK(accumulate(w.begin(), w.end(), 0) == 27);

  std::string s = "banana split";
  sort(s.begin(), s.end());
  CHECK(s == " aaabilnnpst");
  s.erase(remove(s.begin(), s.end(), 'a'), s.end());
  CHECK(s == " bilnnpst" && find(s.begin(), s.end(), 'l') == s.begin() + 3);

  using It = std::vector<int>::iterator;
  using C = std::vector<int>::const_iterator;
  static_assert(!std::is_pointer_v<It> && !std::is_pointer_v<std::string::iterator>);
  static_assert(std::is_convertible_v<It, C> && !std::is_convertible_v<C, It>);
  static_assert(!std::is_convertible_v<It, int*> && !std::is_convertible_v<int*, It>);
  static_assert(std::is_trivially_copyable_v<It>);
  static_assert(sizeof(It) == sizeof(int*));
  static_assert(std::is_same_v<std::iterator_traits<It>::value_type, int>);
  static_assert(std::is_same_v<std::iterator_traits<C>::reference, const int&>);
  static_assert(std::is_same_v<std::iterator_traits<It>::iterator_category,
                               std::random_access_iterator_tag>);

  C c = v.begin();
  CHECK(c == v.begin() && v.begin() == c && !(c != v.begin()));
  CHECK(c < v.end() && v.end() > c && c <= v.begin() && v.begin() >= c);
  CHECK(v.end() - c == 3 && c - v.begin() == 0 && *(2 + c) == 9 && c[1] == 5);
  It i = v.begin();
  CHECK(*i++ == 1 && *i == 5 && *--i == 1);
  i += 2;
  CHECK(*i == 9);
  i -= 1;
  CHECK(*i == 5 && v.insert(i, 3) == v.begin() + 1);
  CHECK(v.erase(v.cbegin() + 1) == v.begin() + 1 && v.size() == 3);

  std::vector<int>::reverse_iterator r = v.rbegin();
  std::vector<int>::const_reverse_iterator cr = r;
  CHECK(*r == 9 && cr == r && v.rend() - r == 3 && r.base() == v.end());
  CHECK(std::vector<int>(v.rbegin(), v.rend()) == (std::vector<int>{9, 5, 1}));
  const std::string t = "abc";
  CHECK(std::string(t.rbegin(), t.rend()) == "cba" && *t.crbegin() == 'c');
  CHECK(std::string(t.begin(), t.end()) == t);

  int n[1] = {0};
  CHECK(which(v.begin()) == 1 && which(n) == 2);
  CHECK(which(s.begin()) == 3 && which(&s[0]) == 4);
  CHECK(std::string(kind(v.begin())) == "iterator" && std::string(kind(n)) == "pointer");

  struct P {
    int x;
  };
  std::vector<P> p = {{4}, {7}};
  CHECK(p.begin()->x == 4 && (p.end() - 1)->x == 7 && p.rbegin()->x == 7);

  // An empty vector's iterators.
  std::vector<int> e;
  CHECK(e.begin() == e.end() && It() == It());
  std::puts("ok");
}
