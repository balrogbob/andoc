// Declarations of the string class templates.
#ifndef _AC_STRING_FWD_H
#define _AC_STRING_FWD_H

#include <__ac/config.h>

__AC_BEGIN

template<class C> struct char_traits;
template<class T> class allocator;
template<class C, class Tr = char_traits<C>, class A = allocator<C>> class basic_string;
template<class C, class Tr = char_traits<C>> class basic_string_view;

using string = basic_string<char>;
using wstring = basic_string<wchar_t>;
#ifdef __cpp_char8_t
using u8string = basic_string<char8_t>;
#endif
using u16string = basic_string<char16_t>;
using u32string = basic_string<char32_t>;
using string_view = basic_string_view<char>;
using wstring_view = basic_string_view<wchar_t>;
#ifdef __cpp_char8_t
using u8string_view = basic_string_view<char8_t>;
#endif
using u16string_view = basic_string_view<char16_t>;
using u32string_view = basic_string_view<char32_t>;

__AC_END

#endif
