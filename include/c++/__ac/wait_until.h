// Deadlines for __wait_while: a time of the steady clock in nanoseconds.
#ifndef _AC_WAIT_UNTIL_H
#define _AC_WAIT_UNTIL_H

#include <__ac/deadline.h>
#include <atomic>

__AC_BEGIN
namespace __detail {

template<class F, class R, class P>
bool __wait_while_for(const volatile void* address, F blocked, const chrono::duration<R, P>& d) {
  long long until = (chrono::steady_clock::now().time_since_epoch() + __clamp_ns(d)).count();
  return __wait_while(address, blocked, &until);
}
template<class F, class C, class D>
bool __wait_while_until(const volatile void* address, F blocked, const chrono::time_point<C, D>& t) {
  do {
    if (__wait_while_for(address, blocked, t - C::now()))
      return true;
  } while (C::now() < t);
  return false;
}

}
__AC_END

#endif
