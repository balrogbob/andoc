// thread_local variables that need code: the functions _ZTW and _ZTH.
// flags: -pthread
extern "C" int printf(const char *, ...);
#if PART == 1
struct T { int v; T(int v); ~T(); };
int calc();
thread_local int plain = 5;
thread_local int dyn = calc();
thread_local T obj(3);
static thread_local T sobj(4);
extern thread_local int ext;
extern thread_local T extobj;
struct S { static thread_local int m; static inline thread_local T im{6}; static thread_local const int k = 3; };
thread_local int S::m = calc();
inline thread_local int il = calc();
inline thread_local int ilp = 4;
extern thread_local int extc; extern thread_local int &refv; __thread int gt = 4;
int use() { return plain + dyn + obj.v + sobj.v + ext + extobj.v + S::m + S::im.v + il + ilp + extc + refv; }
#else
struct T { int v; T(int v); ~T(); };
T::T(int v) : v(v) { printf("+%d ", v); } T::~T() { printf("-%d ", v); }
int cnt; int calc() { return ++cnt; }
thread_local int ext = calc(); thread_local T extobj(9); thread_local int extc = 7;
thread_local int &refv = ext;
int use(); void *th(void *) { printf("%d ", use()); return 0; }
extern "C" int pthread_create(unsigned long *, const void *, void *(*)(void *), void *); extern "C" int pthread_join(unsigned long, void **);
int main() { printf("start "); printf("%d\n", use()); printf("%d\n", use()); unsigned long t; for (int i = 0; i < 2; i++) { pthread_create(&t, 0, th, 0); pthread_join(t, 0); printf("\n"); } }
#endif
