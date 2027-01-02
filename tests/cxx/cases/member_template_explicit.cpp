// Explicit specialization of a member template of a class template.
// flags: -std=c++20
#include <cstddef>
template <class T, class D = std::nullptr_t> class Own;
template <class T, class D> class Own {
public:
  T *ptr;
  template <class U, class V> friend class Own;
  template <class U> static inline T *cast(U *ptr) { return ptr; }
};
template <> template <class U> inline void *Own<void>::cast(U *ptr) { return (char *)ptr + 1; }
template <> template <class U> inline const void *Own<const void>::cast(U *ptr) { return ptr; }
int main() {
  int i;
  return (char *)Own<void>::cast(&i) - (char *)&i - 1;
}
