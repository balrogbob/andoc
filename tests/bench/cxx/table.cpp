// constexpr tables.
#include <array>
#include <cstdint>
#include <cstdio>
constexpr std::array<uint32_t, 256> make() {
  std::array<uint32_t, 256> t{};
  for (uint32_t i = 0; i < 256; i++) {
    uint32_t c = i;
    for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
    t[i] = c;
  }
  return t;
}
constexpr auto crc_table = make();
constexpr int pop(unsigned x) { int n = 0; for (; x; x &= x - 1) n++; return n; }
template<int N> struct Pops { int v[N]; constexpr Pops() : v() { for (int i = 0; i < N; i++) v[i] = pop(i); } };
constexpr Pops<256> pops;
__attribute__((noinline)) uint32_t crc(const std::array<unsigned char, 4096> &b) {
  uint32_t c = ~0u;
  for (unsigned char x : b) c = crc_table[(c ^ x) & 255] ^ (c >> 8);
  return ~c;
}
int main() {
  std::array<unsigned char, 4096> b;
  for (size_t i = 0; i < b.size(); i++) b[i] = i * 31;
  uint32_t s = 0;
  long n = 0;
  for (int k = 0; k < 40000; k++) {
    b[k & 4095] ^= k;
    s ^= crc(b);
    for (int i = 0; i < 1000; i++) n += pops.v[(i * k) & 255];
  }
  printf("%u %ld\n", s, n);
}
