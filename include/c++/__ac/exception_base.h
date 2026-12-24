// std::exception and the terminate functions. The ABI fixes these names.
#ifndef _AC_EXCEPTION_BASE_H
#define _AC_EXCEPTION_BASE_H

#include <__ac/config.h>

namespace std {

class exception {
public:
  exception() noexcept = default;
  exception(const exception&) noexcept = default;
  exception& operator=(const exception&) noexcept = default;
  virtual ~exception() noexcept;
  virtual const char* what() const noexcept;
};

class bad_exception : public exception {
public:
  ~bad_exception() noexcept override;
  const char* what() const noexcept override;
};

using terminate_handler = void (*)();
terminate_handler set_terminate(terminate_handler) noexcept;
terminate_handler get_terminate() noexcept;
[[noreturn]] void terminate() noexcept;

bool uncaught_exception() noexcept;
int uncaught_exceptions() noexcept;

}

#endif
