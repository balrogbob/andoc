// Building, comparing and searching strings.
#include <cstdio>
#include <string>
#include <vector>
__attribute__((noinline)) std::string join(const std::vector<std::string> &v, char sep) {
  std::string s;
  for (const std::string &e : v) { if (!s.empty()) s += sep; s += e; }
  return s;
}
__attribute__((noinline)) std::string escape(const std::string &a) {
  std::string s;
  for (char c : a) { if (c == ',') { s += '\\'; s += 'x'; } else s.push_back(c); }
  return s;
}
int main() {
  unsigned long s = 0;
  std::vector<std::string> words;
  for (int i = 0; i < 2000; i++) words.push_back("w" + std::to_string(i * 7919));
  for (int k = 0; k < 500; k++) {
    std::string j = join(words, ',');
    std::string e = escape(j);
    s = s * 3 + e.size() + e[k];
    size_t n = 0;
    for (size_t p = 0; (p = j.find(',', p)) != std::string::npos; p++) n++;
    s += n;
    std::string a = j.substr(k, 12) + "-" + words[k];
    if (a < words[k + 1]) s++;
    if (a == words[k]) s += 5;
  }
  printf("%lu\n", s);
}
