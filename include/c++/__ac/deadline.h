// Turns time points and durations into what pthreads and nanosleep take.
#ifndef _AC_DEADLINE_H
#define _AC_DEADLINE_H

#include <chrono>

__AC_BEGIN
namespace __detail {

// A duration that is not negative and does not overflow nanoseconds.
template<class R, class P>
chrono::nanoseconds __clamp_ns(const chrono::duration<R, P>& d) {
  using ns = chrono::nanoseconds;
  if (d <= d.zero())
    return ns::zero();
  if (chrono::duration<long double>(d) >= chrono::duration<long double>(1e9L))
    return ns(1000000000000000000ll);  // some thirty years
  return chrono::ceil<ns>(d);
}
inline timespec __to_timespec(chrono::nanoseconds d) {
  long long n = d.count();
  return {static_cast<time_t>(n / 1000000000), static_cast<long>(n % 1000000000)};
}
// The absolute CLOCK_REALTIME time a duration from now.
template<class R, class P>
timespec __realtime_after(const chrono::duration<R, P>& d) {
  auto now = chrono::system_clock::now().time_since_epoch();
  return __to_timespec(now + __clamp_ns(d));
}

}
__AC_END

#endif
