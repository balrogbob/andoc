// std::byte
#ifndef _AC_BYTE_H
#define _AC_BYTE_H

#include <type_traits>

__AC_BEGIN

enum class byte : unsigned char {};

constexpr byte operator|(byte a, byte b) noexcept { return byte(unsigned(a) | unsigned(b)); }
constexpr byte operator&(byte a, byte b) noexcept { return byte(unsigned(a) & unsigned(b)); }
constexpr byte operator^(byte a, byte b) noexcept { return byte(unsigned(a) ^ unsigned(b)); }
constexpr byte operator~(byte a) noexcept { return byte(~unsigned(a)); }
constexpr byte& operator|=(byte& a, byte b) noexcept { return a = a | b; }
constexpr byte& operator&=(byte& a, byte b) noexcept { return a = a & b; }
constexpr byte& operator^=(byte& a, byte b) noexcept { return a = a ^ b; }
template<class I, enable_if_t<is_integral_v<I>, int> = 0>
constexpr byte operator<<(byte b, I n) noexcept { return byte(unsigned(b) << n); }
template<class I, enable_if_t<is_integral_v<I>, int> = 0>
constexpr byte operator>>(byte b, I n) noexcept { return byte(unsigned(b) >> n); }
template<class I, enable_if_t<is_integral_v<I>, int> = 0>
constexpr byte& operator<<=(byte& b, I n) noexcept { return b = b << n; }
template<class I, enable_if_t<is_integral_v<I>, int> = 0>
constexpr byte& operator>>=(byte& b, I n) noexcept { return b = b >> n; }
template<class I, enable_if_t<is_integral_v<I>, int> = 0>
constexpr I to_integer(byte b) noexcept { return I(b); }

__AC_END

#endif
