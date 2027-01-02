// collate and messages of <locale>.
#include <algorithm>
#include <cstdio>
#include <locale>
#include <string>
#include <vector>

struct Backwards : std::collate<char> {
  int do_compare(const char* a, const char* ae, const char* b, const char* be) const override {
    return std::collate<char>::do_compare(b, be, a, ae);
  }
};

int main() {
  std::locale c = std::locale::classic();
  auto& f = std::use_facet<std::collate<char>>(c);
  std::string a = "abc", b = "abd", d = "ab";
  auto cmp = [&](const std::string& x, const std::string& y) {
    int r = f.compare(x.data(), x.data() + x.size(), y.data(), y.data() + y.size());
    return (r > 0) - (r < 0);
  };
  printf("%d %d %d %d\n", cmp(a, b), cmp(a, a), cmp(a, d), cmp(d, a));
  printf("%s %d\n", f.transform(a.data(), a.data() + 2).c_str(),
         f.hash(a.data(), a.data() + 2) == f.hash(d.data(), d.data() + 2));
  printf("%d %d\n", c(a, b), std::has_facet<std::collate<wchar_t>>(c));
  std::vector<std::string> v = {"pear", "apple", "fig"};
  std::locale back(c, new Backwards);
  std::sort(v.begin(), v.end(), back);
  printf("%s %s %s\n", v[0].c_str(), v[1].c_str(), v[2].c_str());
  auto& m = std::use_facet<std::messages<char>>(c);
  std::messages_base::catalog cat = m.open("no such catalog", c);
  printf("%s\n", m.get(cat, 0, 1, "default").c_str());
}
