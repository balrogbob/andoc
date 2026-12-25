// The address of an object whose class is incomplete.
struct T; extern T t; void *g(T *p) { return p; }
template<class X> struct Q; extern Q<int> q;
int main() { T *p = &t; Q<int> *z = &q; return g(&t) == p && (void *) z != p ? 0 : 1; }
struct T { int a; } t;
template<class X> struct Q { X a; }; Q<int> q;
