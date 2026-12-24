// The byte string hash of std::hash.
#include <__ac/hash.h>

namespace std { inline namespace __ac { namespace __detail {

// MurmurHash2, 64-bit (public domain algorithm by Austin Appleby).
size_t __hash_bytes(const void* p, size_t n, size_t seed) noexcept {
  const unsigned long long m = 0xc6a4a7935bd1e995ULL;
  unsigned long long h = (seed ^ 0xe17a1465ULL) ^ (n * m);
  const unsigned char* s = static_cast<const unsigned char*>(p);
  for (; n >= 8; s += 8, n -= 8) {
    unsigned long long k;
    __builtin_memcpy(&k, s, 8);
    k *= m;
    k ^= k >> 47;
    h = (h ^ (k * m)) * m;
  }
  if (n) {
    unsigned long long k = 0;
    __builtin_memcpy(&k, s, n);
    h = (h ^ k) * m;
  }
  h ^= h >> 47;
  h *= m;
  h ^= h >> 47;
  return static_cast<size_t>(h);
}

}}}
