/* atomic.c - the functions of <stdatomic.h> that are not generic, for uses
 * that are not macro calls (&atomic_thread_fence). */
#include "c23.h"

typedef struct { _Atomic _Bool val; } atomic_flag;

void atomic_thread_fence(int order) {
  (void)order;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
}
void atomic_signal_fence(int order) {
  (void)order;
  __atomic_signal_fence(__ATOMIC_SEQ_CST);
}
_Bool atomic_flag_test_and_set_explicit(volatile atomic_flag *f, int order) {
  (void)order;
  return __atomic_exchange_n(&f->val, 1, __ATOMIC_SEQ_CST);
}
_Bool atomic_flag_test_and_set(volatile atomic_flag *f) {
  return __atomic_exchange_n(&f->val, 1, __ATOMIC_SEQ_CST);
}
void atomic_flag_clear_explicit(volatile atomic_flag *f, int order) {
  (void)order;
  __atomic_store_n(&f->val, 0, __ATOMIC_SEQ_CST);
}
void atomic_flag_clear(volatile atomic_flag *f) {
  __atomic_store_n(&f->val, 0, __ATOMIC_SEQ_CST);
}
