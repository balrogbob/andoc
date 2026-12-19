#include <stdexcept>
template <class T> inline int thrower(T v) { if (v > 0) throw std::runtime_error("boom"); return 0; }
inline int inl_fn(int v) { try { return thrower(v); } catch (std::exception &) { return -1; } }
