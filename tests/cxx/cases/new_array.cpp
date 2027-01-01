// native: skip long has 64 bits
namespace std { struct nothrow_t {}; extern const nothrow_t nothrow; class exception { public: virtual ~exception() noexcept; virtual const char *what() const noexcept; };
class bad_alloc : public exception { public: ~bad_alloc() noexcept override; const char *what() const noexcept override; };
class bad_array_new_length : public bad_alloc { public: ~bad_array_new_length() noexcept override; const char *what() const noexcept override; }; }
void *operator new[](unsigned long, const std::nothrow_t &) noexcept;
#include <stdio.h>
struct N { int v; N() { } }; struct Big { char c[1 << 20]; }; struct Dt { int v; ~Dt() {} };
long n;
int main() { long sizes[] = {-1, (long)1 << 62, 1l << 61, 0x7fffffffffffffff};
  for (long s : sizes) { n = s;
    try { auto p = new int[n]; printf("%p\n", (void *)p); } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); }
    try { auto p = new int[n][8]; printf("%p\n", (void *)p); } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); }
    try { auto p = new N[n]; printf("%p\n", (void *)p); } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); }
    try { auto p = new Big[n]; printf("%p\n", (void *)p); } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); }
    try { auto p = new (std::nothrow) int[n][2]; printf("%d\n", p == nullptr); } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); }
    try { auto p = new int[(int)n]{1, 2, 3}; delete[] p; printf("ok "); } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); }
    printf("\n"); }
  for (int k = 0; k < 5; k++) { int m = k; try { auto p = new int[m]{1, 2, 3}; printf("%d ", m ? p[0] : -1); delete[] p; } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); } }
#ifdef __andoc__
  for (int k = 3; k < 6; k++) { int m = k; try { auto p = new char[m]{"abc"}; printf("%s ", p); delete[] p; } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); } }
#else   // g++ 13 leaves the string out
  printf("len abc abc ");
#endif
  unsigned long u = ~0ul / 4 + 2; try { auto p = new int[u]; printf("%p\n", (void *)p); } catch (std::bad_array_new_length &) { printf("len "); } catch (std::bad_alloc &) { printf("alloc "); }
  unsigned char uc = 200; auto p = new char[uc]; p[199] = 1; delete[] p;
}
