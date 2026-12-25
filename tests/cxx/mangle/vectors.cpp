typedef int v4si __attribute__((vector_size(16)));
typedef float v2sf __attribute__((vector_size(8)));
typedef unsigned char v16qu __attribute__((vector_size(16)));
typedef long v2di __attribute__((vector_size(16)));
void a(v4si, v4si *, const v4si &) {}
v2sf b(v2sf, v16qu) { return v2sf(); }
template <class T> struct S { void m(T); };
template <class T> void S<T>::m(T) {}
template struct S<v4si>;
template struct S<v2di>;
void c(S<v2sf>, v2sf) {}
