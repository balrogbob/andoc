// The error categories and system_error.
#include <cstdlib>
#include <cstring>
#include <new>
#include <system_error>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace std { inline namespace __ac {

error_category::~error_category() {}
error_condition error_category::default_error_condition(int ev) const noexcept {
  return error_condition(ev, *this);
}
bool error_category::equivalent(int ev, const error_condition& c) const noexcept {
  return default_error_condition(ev) == c;
}
bool error_category::equivalent(const error_code& code, int cond) const noexcept {
  return code.category() == *this && code.value() == cond;
}

namespace {

// strerror_r is either XSI's (returns int) or GNU's (returns the string).
[[maybe_unused]] const char* pick(int failed, const char* buf) { return failed ? "Unknown error" : buf; }
[[maybe_unused]] const char* pick(const char* s, const char*) { return s; }

string describe(int ev) {
  char buf[128];
#if defined(_WIN32)
#define strerror_r(ev, buf, size) strerror_s(buf, size, ev)
#endif
  return pick(strerror_r(ev, buf, sizeof buf), buf);
}

struct generic_cat : error_category {
  constexpr generic_cat() noexcept = default;
  const char* name() const noexcept override { return "generic"; }
  string message(int ev) const override { return describe(ev); }
};
#ifdef _WIN32
constexpr struct {
  int win;
  errc portable;
} known[] = {
    {ERROR_SUCCESS, errc()},
    {ERROR_INVALID_FUNCTION, errc::function_not_supported},
    {ERROR_FILE_NOT_FOUND, errc::no_such_file_or_directory},
    {ERROR_PATH_NOT_FOUND, errc::no_such_file_or_directory},
    {ERROR_BAD_NETPATH, errc::no_such_file_or_directory},
    {ERROR_BAD_NET_NAME, errc::no_such_file_or_directory},
    {ERROR_BAD_PATHNAME, errc::no_such_file_or_directory},
    {ERROR_INVALID_NAME, errc::no_such_file_or_directory},
    {ERROR_TOO_MANY_OPEN_FILES, errc::too_many_files_open},
    {ERROR_OPEN_FILES, errc::device_or_resource_busy},
    {ERROR_ACCESS_DENIED, errc::permission_denied},
    {ERROR_CANNOT_MAKE, errc::permission_denied},
    {ERROR_CURRENT_DIRECTORY, errc::permission_denied},
    {ERROR_NOACCESS, errc::permission_denied},
    {ERROR_SHARING_VIOLATION, errc::permission_denied},
    {ERROR_WRITE_PROTECT, errc::permission_denied},
    {ERROR_NETWORK_ACCESS_DENIED, errc::permission_denied},
    {ERROR_PRIVILEGE_NOT_HELD, errc::operation_not_permitted},
    {ERROR_INVALID_HANDLE, errc::invalid_argument},
    {ERROR_INVALID_PARAMETER, errc::invalid_argument},
    {ERROR_NEGATIVE_SEEK, errc::invalid_argument},
    {ERROR_NOT_A_REPARSE_POINT, errc::invalid_argument},
    {ERROR_ARENA_TRASHED, errc::not_enough_memory},
    {ERROR_NOT_ENOUGH_MEMORY, errc::not_enough_memory},
    {ERROR_OUTOFMEMORY, errc::not_enough_memory},
    {ERROR_BAD_UNIT, errc::no_such_device},
    {ERROR_DEV_NOT_EXIST, errc::no_such_device},
    {ERROR_INVALID_DRIVE, errc::no_such_device},
    {ERROR_NOT_SAME_DEVICE, errc::cross_device_link},
    {ERROR_NOT_READY, errc::resource_unavailable_try_again},
    {ERROR_RETRY, errc::resource_unavailable_try_again},
    {ERROR_SEEK, errc::io_error},
    {ERROR_WRITE_FAULT, errc::io_error},
    {ERROR_READ_FAULT, errc::io_error},
    {ERROR_OPEN_FAILED, errc::io_error},
    {ERROR_CANTOPEN, errc::io_error},
    {ERROR_CANTREAD, errc::io_error},
    {ERROR_CANTWRITE, errc::io_error},
    {ERROR_LOCK_VIOLATION, errc::no_lock_available},
    {ERROR_SHARING_BUFFER_EXCEEDED, errc::no_lock_available},
    {ERROR_DISK_FULL, errc::no_space_on_device},
    {ERROR_HANDLE_DISK_FULL, errc::no_space_on_device},
    {ERROR_NOT_SUPPORTED, errc::not_supported},
    {ERROR_ALREADY_EXISTS, errc::file_exists},
    {ERROR_FILE_EXISTS, errc::file_exists},
    {ERROR_BROKEN_PIPE, errc::broken_pipe},
    {ERROR_BUFFER_OVERFLOW, errc::filename_too_long},
    {ERROR_FILENAME_EXCED_RANGE, errc::filename_too_long},
    {ERROR_BUSY, errc::device_or_resource_busy},
    {ERROR_BUSY_DRIVE, errc::device_or_resource_busy},
    {ERROR_DEVICE_IN_USE, errc::device_or_resource_busy},
    {ERROR_DIR_NOT_EMPTY, errc::directory_not_empty},
    {ERROR_DIRECTORY, errc::not_a_directory},
    {ERROR_OPERATION_ABORTED, errc::operation_canceled},
    {ERROR_CANT_RESOLVE_FILENAME, errc::too_many_symbolic_link_levels},
    {ERROR_TIMEOUT, errc::timed_out},
};
#endif

struct system_cat : error_category {
  constexpr system_cat() noexcept = default;
  const char* name() const noexcept override { return "system"; }
#ifdef _WIN32
  // The errors of GetLastError.
  string message(int ev) const override {
    char buf[512];
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                             static_cast<DWORD>(ev), 0, buf, sizeof buf, nullptr);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == '.'))
      n--;
    return n ? string(buf, n) : "Unknown error " + to_string(ev);
  }
  error_condition default_error_condition(int ev) const noexcept override {
    for (const auto& k : known)
      if (k.win == ev)
        return make_error_condition(k.portable);
    return error_condition(ev, *this);
  }
#else
  string message(int ev) const override { return describe(ev); }
  // errno values are the generic ones.
  error_condition default_error_condition(int ev) const noexcept override {
    if (ev >= 0 && ev < 134)
      return error_condition(ev, generic_category());
    return error_condition(ev, *this);
  }
#endif
};

// Never destroyed: error codes may be used during exit.
template<class T>
union immortal {
  T object;
  constexpr immortal() : object() {}
  ~immortal() {}
};
immortal<generic_cat> generic_object;
immortal<system_cat> system_object;

string joined(const char* what, const error_code& ec) {
  string s(what);
  if (!s.empty())
    s += ": ";
  s += ec.message();
  return s;
}

}

const error_category& generic_category() noexcept { return generic_object.object; }
const error_category& system_category() noexcept { return system_object.object; }

system_error::system_error(error_code ec) : runtime_error(ec.message()), __code(ec) {}
system_error::system_error(error_code ec, const string& what)
    : runtime_error(joined(what.c_str(), ec)), __code(ec) {}
system_error::system_error(error_code ec, const char* what)
    : runtime_error(joined(what, ec)), __code(ec) {}
system_error::system_error(int ev, const error_category& cat)
    : system_error(error_code(ev, cat)) {}
system_error::system_error(int ev, const error_category& cat, const string& what)
    : system_error(error_code(ev, cat), what) {}
system_error::system_error(int ev, const error_category& cat, const char* what)
    : system_error(error_code(ev, cat), what) {}
system_error::~system_error() noexcept {}

void __throw_system_error(int ev) {
#if defined(__cpp_exceptions)
  throw system_error(error_code(ev, generic_category()));
#else
  (void)ev;
  abort();
#endif
}
void __throw_system_error(int ev, const char* what) {
#if defined(__cpp_exceptions)
  throw system_error(error_code(ev, generic_category()), what);
#else
  (void)ev;
  (void)what;
  abort();
#endif
}

}}
