// monostate, which <variant> and <format> have.
#ifndef _AC_MONOSTATE_H
#define _AC_MONOSTATE_H

#include <__ac/three_way.h>

__AC_BEGIN

struct monostate {};
constexpr bool operator==(monostate, monostate) noexcept { return true; }
constexpr bool operator!=(monostate, monostate) noexcept { return false; }
#if __AC_CXX20
constexpr strong_ordering operator<=>(monostate, monostate) noexcept { return strong_ordering::equal; }
#endif
constexpr bool operator<(monostate, monostate) noexcept { return false; }
constexpr bool operator>(monostate, monostate) noexcept { return false; }
constexpr bool operator<=(monostate, monostate) noexcept { return true; }
constexpr bool operator>=(monostate, monostate) noexcept { return true; }

__AC_END

#endif
