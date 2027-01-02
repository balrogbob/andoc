// One statement with thousands of calls that are inlined: memory and time must
// grow with its length, not with the square.
#include <stdio.h>
#include <initializer_list>
#include <string_view>
#include <tuple>
struct Entry {
  int key;
  std::tuple<std::string_view, std::string_view, int> value;
};
struct Table {
  size_t n = 0, sum = 0;
  Table(std::initializer_list<Entry> l) {
    for (const Entry& e : l) {
      n++;
      sum += size_t(e.key) * std::get<0>(e.value).size() + std::get<1>(e.value).size() + size_t(std::get<2>(e.value));
    }
  }
};
#define E1(k) {k, std::make_tuple(std::string_view("name"), std::string_view("a longer text" #k), k % 7)},
#define E4(k) E1(k) E1(k + 1) E1(k + 2) E1(k + 3)
#define E16(k) E4(k) E4(k + 4) E4(k + 8) E4(k + 12)
#define E64(k) E16(k) E16(k + 16) E16(k + 32) E16(k + 48)
#define E256(k) E64(k) E64(k + 64) E64(k + 128) E64(k + 192)
static const Table table = {E256(0) E256(256) E256(512) E256(768)};
int main() { printf("%zu %zu\n", table.n, table.sum); }
