#include <cstdio>
#include <iostream>
#include <sstream>
int main() {
  unsigned long s = 0;
  for (int k = 0; k < 300; k++) {
    std::ostringstream o;
    for (int i = 0; i < 1000; i++) o << i * k << ' ' << "ab" << i * 0.5 << '\n';
    std::istringstream in(o.str());
    int a; std::string w;
    while (in >> a >> w) s = s * 3 + a + w.size();
  }
  std::cout << s << std::endl;
}
