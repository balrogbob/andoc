#include <tuple>
#include <mutex>
int main() {
  int a = 1, b = 2;
  std::tuple<int &, int &> t(a, b);
  std::get<0>(t) = 5;
  const std::tuple<int, char> c{4, 'c'};
  return a - 5 + std::get<0>(c) - 4 + std::get<1>(c) - 'c' + std::get<char>(c) - 'c';
}
