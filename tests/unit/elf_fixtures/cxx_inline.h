// Shared header: each translation unit that includes it gets its own COMDAT
// copies of these functions, which the linker must merge.
template <class T> T cxx_twice(T x) { return x + x; }
inline int cxx_sq(int x) { return x * x + 1; }
static inline int cxx_local(int x) { return x - 1; }
