// The results of operator<=>.
#ifndef _AC_COMPARE_TYPES_H
#define _AC_COMPARE_TYPES_H

#include <__ac/config.h>

#if __AC_CXX20

__AC_BEGIN

// What the types compare with: only the literal 0 converts to it.
struct __zero {
  consteval __zero(__zero*) noexcept {}
};

// The values are part of the ABI: less -1, equal 0, greater 1, unordered 2.
class partial_ordering {
  signed char __v;
  constexpr explicit partial_ordering(signed char v) noexcept : __v(v) {}
  friend class weak_ordering;
  friend class strong_ordering;

 public:
  static const partial_ordering less;
  static const partial_ordering equivalent;
  static const partial_ordering greater;
  static const partial_ordering unordered;

  friend constexpr bool operator==(partial_ordering a, __zero) noexcept { return a.__v == 0; }
  friend constexpr bool operator==(partial_ordering, partial_ordering) = default;
  friend constexpr bool operator<(partial_ordering a, __zero) noexcept { return a.__v == -1; }
  friend constexpr bool operator>(partial_ordering a, __zero) noexcept { return a.__v == 1; }
  friend constexpr bool operator<=(partial_ordering a, __zero) noexcept { return a.__v <= 0; }
  friend constexpr bool operator>=(partial_ordering a, __zero) noexcept { return a.__v == 0 || a.__v == 1; }
  friend constexpr bool operator<(__zero, partial_ordering b) noexcept { return b.__v == 1; }
  friend constexpr bool operator>(__zero, partial_ordering b) noexcept { return b.__v == -1; }
  friend constexpr bool operator<=(__zero, partial_ordering b) noexcept { return b.__v == 0 || b.__v == 1; }
  friend constexpr bool operator>=(__zero, partial_ordering b) noexcept { return b.__v <= 0; }
  friend constexpr partial_ordering operator<=>(partial_ordering a, __zero) noexcept { return a; }
  friend constexpr partial_ordering operator<=>(__zero, partial_ordering b) noexcept {
    return partial_ordering(b.__v == 1 ? -1 : b.__v == -1 ? 1 : b.__v);
  }
};
inline constexpr partial_ordering partial_ordering::less(-1);
inline constexpr partial_ordering partial_ordering::equivalent(0);
inline constexpr partial_ordering partial_ordering::greater(1);
inline constexpr partial_ordering partial_ordering::unordered(2);

class weak_ordering {
  signed char __v;
  constexpr explicit weak_ordering(signed char v) noexcept : __v(v) {}
  friend class strong_ordering;

 public:
  static const weak_ordering less;
  static const weak_ordering equivalent;
  static const weak_ordering greater;

  constexpr operator partial_ordering() const noexcept { return partial_ordering(__v); }

  friend constexpr bool operator==(weak_ordering a, __zero) noexcept { return a.__v == 0; }
  friend constexpr bool operator==(weak_ordering, weak_ordering) = default;
  friend constexpr bool operator<(weak_ordering a, __zero) noexcept { return a.__v < 0; }
  friend constexpr bool operator>(weak_ordering a, __zero) noexcept { return a.__v > 0; }
  friend constexpr bool operator<=(weak_ordering a, __zero) noexcept { return a.__v <= 0; }
  friend constexpr bool operator>=(weak_ordering a, __zero) noexcept { return a.__v >= 0; }
  friend constexpr bool operator<(__zero, weak_ordering b) noexcept { return b.__v > 0; }
  friend constexpr bool operator>(__zero, weak_ordering b) noexcept { return b.__v < 0; }
  friend constexpr bool operator<=(__zero, weak_ordering b) noexcept { return b.__v >= 0; }
  friend constexpr bool operator>=(__zero, weak_ordering b) noexcept { return b.__v <= 0; }
  friend constexpr weak_ordering operator<=>(weak_ordering a, __zero) noexcept { return a; }
  friend constexpr weak_ordering operator<=>(__zero, weak_ordering b) noexcept { return weak_ordering(-b.__v); }
};
inline constexpr weak_ordering weak_ordering::less(-1);
inline constexpr weak_ordering weak_ordering::equivalent(0);
inline constexpr weak_ordering weak_ordering::greater(1);

class strong_ordering {
  signed char __v;
  constexpr explicit strong_ordering(signed char v) noexcept : __v(v) {}

 public:
  static const strong_ordering less;
  static const strong_ordering equal;
  static const strong_ordering equivalent;
  static const strong_ordering greater;

  constexpr operator partial_ordering() const noexcept { return partial_ordering(__v); }
  constexpr operator weak_ordering() const noexcept { return weak_ordering(__v); }

  friend constexpr bool operator==(strong_ordering a, __zero) noexcept { return a.__v == 0; }
  friend constexpr bool operator==(strong_ordering, strong_ordering) = default;
  friend constexpr bool operator<(strong_ordering a, __zero) noexcept { return a.__v < 0; }
  friend constexpr bool operator>(strong_ordering a, __zero) noexcept { return a.__v > 0; }
  friend constexpr bool operator<=(strong_ordering a, __zero) noexcept { return a.__v <= 0; }
  friend constexpr bool operator>=(strong_ordering a, __zero) noexcept { return a.__v >= 0; }
  friend constexpr bool operator<(__zero, strong_ordering b) noexcept { return b.__v > 0; }
  friend constexpr bool operator>(__zero, strong_ordering b) noexcept { return b.__v < 0; }
  friend constexpr bool operator<=(__zero, strong_ordering b) noexcept { return b.__v >= 0; }
  friend constexpr bool operator>=(__zero, strong_ordering b) noexcept { return b.__v <= 0; }
  friend constexpr strong_ordering operator<=>(strong_ordering a, __zero) noexcept { return a; }
  friend constexpr strong_ordering operator<=>(__zero, strong_ordering b) noexcept { return strong_ordering(-b.__v); }
};
inline constexpr strong_ordering strong_ordering::less(-1);
inline constexpr strong_ordering strong_ordering::equal(0);
inline constexpr strong_ordering strong_ordering::equivalent(0);
inline constexpr strong_ordering strong_ordering::greater(1);

constexpr bool is_eq(partial_ordering o) noexcept { return o == 0; }
constexpr bool is_neq(partial_ordering o) noexcept { return o != 0; }
constexpr bool is_lt(partial_ordering o) noexcept { return o < 0; }
constexpr bool is_lteq(partial_ordering o) noexcept { return o <= 0; }
constexpr bool is_gt(partial_ordering o) noexcept { return o > 0; }
constexpr bool is_gteq(partial_ordering o) noexcept { return o >= 0; }

__AC_END

#endif
#endif
