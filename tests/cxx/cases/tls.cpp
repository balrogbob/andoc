// thread_local variables with dynamic initialization, in one file.
// native: skip needs pthreads
extern "C" int printf(const char *, ...);
extern "C" int pthread_create(unsigned long *, const void *, void *(*)(void *), void *);
extern "C" int pthread_join(unsigned long, void **);
struct T { int v; T(int v = 1) : v(v) { printf("+%d ", v); } ~T() { printf("-%d ", v); } void hit() { v += 100; } };
int count;
int next() { return ++count; }
extern thread_local int later;
int early() { return later; }
thread_local int later = 5;
namespace { thread_local T hidden(2); }
static thread_local T arr[2] = {T(3), T(4)};
struct S { static thread_local T a; static inline thread_local int n = next(); static thread_local constexpr int k = 8; int get(); };
thread_local T S::a = 5;
int S::get() { return a.v + n + k; }
thread_local int self = self + next();
thread_local int &ref = self;
thread_local int *ptr = &self;
int f() { static thread_local T local(6); local.hit(); return local.v; }
void work() {
  hidden.hit(); arr[1].hit(); extern thread_local int self;
  printf("[%d %d %d %d %d %d %d] ", early(), hidden.v, arr[1].v, S().get(), self > 0, &ref == ptr && ptr == &self, f());
  auto l = [] { return hidden.v + S::n * 0; };
  printf("%d ", l());
}
void *run(void *) { work(); work(); printf("end "); return nullptr; }
int main() {
  for (int i = 0; i < 2; i++) { unsigned long t; pthread_create(&t, nullptr, run, nullptr); pthread_join(t, nullptr); printf("\n"); }
  work();
  printf("\n");
}
