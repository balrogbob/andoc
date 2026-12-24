// Empty bases that delete the copy or move operations a wrapper may not have.
#ifndef _AC_GATES_H
#define _AC_GATES_H

#include <__ac/config.h>

__AC_BEGIN
namespace __detail {

// Tag (the wrapper itself) keeps the bases of nested wrappers apart.
template<bool, class Tag> struct __copy_ctor {};
template<class Tag> struct __copy_ctor<false, Tag> {
  __copy_ctor() = default;
  __copy_ctor(const __copy_ctor&) = delete;
  __copy_ctor(__copy_ctor&&) = default;
  __copy_ctor& operator=(const __copy_ctor&) = default;
  __copy_ctor& operator=(__copy_ctor&&) = default;
};
template<bool, class Tag> struct __move_ctor {};
template<class Tag> struct __move_ctor<false, Tag> {
  __move_ctor() = default;
  __move_ctor(const __move_ctor&) = default;
  __move_ctor(__move_ctor&&) = delete;
  __move_ctor& operator=(const __move_ctor&) = default;
  __move_ctor& operator=(__move_ctor&&) = default;
};
template<bool, class Tag> struct __copy_assign {};
template<class Tag> struct __copy_assign<false, Tag> {
  __copy_assign() = default;
  __copy_assign(const __copy_assign&) = default;
  __copy_assign(__copy_assign&&) = default;
  __copy_assign& operator=(const __copy_assign&) = delete;
  __copy_assign& operator=(__copy_assign&&) = default;
};
template<bool, class Tag> struct __move_assign {};
template<class Tag> struct __move_assign<false, Tag> {
  __move_assign() = default;
  __move_assign(const __move_assign&) = default;
  __move_assign(__move_assign&&) = default;
  __move_assign& operator=(const __move_assign&) = default;
  __move_assign& operator=(__move_assign&&) = delete;
};

}
__AC_END

#endif
