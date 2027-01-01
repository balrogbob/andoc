// filesystem_win.h - what <filesystem> needs of Windows. Part of filesystem.cpp.
//
// Symbolic links need a privilege or the developer mode. A junction counts as a
// symbolic link, so that remove_all does not go through it. Of the permissions
// there is only whether a file can be written.

namespace {

error_code last_error() { return error_code(static_cast<int>(GetLastError()), system_category()); }
// True on success.
bool check(BOOL ok, error_code& ec) {
  if (ok) {
    ec.clear();
    return true;
  }
  ec = last_error();
  return false;
}
bool is_absent(const error_code& ec) { return ec == errc::no_such_file_or_directory; }

struct file {
  HANDLE h;
  file(const path& p, DWORD access, bool follow = true)
      : h(CreateFileW(p.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      nullptr, OPEN_EXISTING,
                      FILE_FLAG_BACKUP_SEMANTICS | (follow ? 0 : FILE_FLAG_OPEN_REPARSE_POINT),
                      nullptr)) {}
  file(const file&) = delete;
  ~file() {
    if (*this)
      CloseHandle(h);
  }
  explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
};

using info = BY_HANDLE_FILE_INFORMATION;
bool get_info(const path& p, info& i, error_code& ec) {
  file f(p, FILE_READ_ATTRIBUTES);
  return check(f && GetFileInformationByHandle(f.h, &i), ec);
}
uintmax_t join(DWORD high, DWORD low) { return static_cast<uintmax_t>(high) << 32 | low; }
bool is_same(const info& a, const info& b) {
  return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh &&
         a.nFileIndexLow == b.nFileIndexLow;
}
bool is_dir(const info& i) { return i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY; }

constexpr long long epoch = 116444736000000000;   // 1970, in 100 ns since 1601
file_time_type time_of(const info& i) {
  long long t = join(i.ftLastWriteTime.dwHighDateTime, i.ftLastWriteTime.dwLowDateTime);
  return file_time_type(chrono::nanoseconds((t - epoch) * 100));
}

// A link that leads elsewhere, as opposed to files with other reparse points,
// for example those that are still in the cloud.
bool is_link(const path& p) {
  WIN32_FIND_DATAW d;
  HANDLE h = FindFirstFileW(p.c_str(), &d);
  if (h == INVALID_HANDLE_VALUE)
    return false;
  FindClose(h);
  return d.dwReserved0 == static_cast<DWORD>(IO_REPARSE_TAG_SYMLINK) ||
         d.dwReserved0 == static_cast<DWORD>(IO_REPARSE_TAG_MOUNT_POINT);
}

file_status get_status(const path& p, bool follow, error_code& ec) {
  DWORD a = GetFileAttributesW(p.c_str());
  if (a == INVALID_FILE_ATTRIBUTES) {
    ec = last_error();
    if (ec.value() == ERROR_SHARING_VIOLATION) {
      ec.clear();
      return file_status(file_type::unknown);
    }
    return file_status(is_absent(ec) ? file_type::not_found : file_type::none);
  }
  ec.clear();
  if (a & FILE_ATTRIBUTE_REPARSE_POINT && is_link(p)) {
    if (!follow)
      return file_status(file_type::symlink, perms::all);
    info i;
    if (!get_info(p, i, ec))
      return file_status(is_absent(ec) ? file_type::not_found : file_type::none);
    a = i.dwFileAttributes;
  }
  return file_status(a & FILE_ATTRIBUTE_DIRECTORY ? file_type::directory : file_type::regular,
                     a & FILE_ATTRIBUTE_READONLY ? static_cast<perms>(0555) : perms::all);
}

// The string of a function that is given a buffer and returns the length, or
// with a buffer that is too short the size it takes.
template<class F> path get_path(F get, error_code& ec) {
  wstring buf(MAX_PATH, L'\0');
  for (;;) {
    DWORD n = get(&buf[0], static_cast<DWORD>(buf.size() + 1));
    if (!check(n != 0, ec))
      return path();
    bool fits = n <= buf.size();
    buf.resize(n);
    if (fits)
      return path(__ac::move(buf));
  }
}

}

path current_path(error_code& ec) {
  return get_path([](wchar_t* s, DWORD n) { return GetCurrentDirectoryW(n, s); }, ec);
}
void current_path(const path& p, error_code& ec) { check(SetCurrentDirectoryW(p.c_str()), ec); }

path absolute(const path& p, error_code& ec) {
  if (p.empty()) {
    ec = make(errc::invalid_argument);
    return path();
  }
  return get_path([&p](wchar_t* s, DWORD n) { return GetFullPathNameW(p.c_str(), n, s, nullptr); }, ec);
}

path canonical(const path& p, error_code& ec) {
  file f(p, FILE_READ_ATTRIBUTES);
  if (!check(static_cast<bool>(f), ec))
    return path();
  path out = get_path([&f](wchar_t* s, DWORD n) {
    return GetFinalPathNameByHandleW(f.h, s, n, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
  }, ec);
  // It starts with \\?\ or \\?\UNC\.
  const wstring& s = out.native();
  if (s.compare(0, 8, L"\\\\?\\UNC\\") == 0)
    return path(L"\\\\" + s.substr(8));
  return s.compare(0, 4, L"\\\\?\\") == 0 ? path(s.substr(4)) : out;
}

bool equivalent(const path& a, const path& b, error_code& ec) {
  info x, y;
  return get_info(a, x, ec) && get_info(b, y, ec) && is_same(x, y);
}
uintmax_t file_size(const path& p, error_code& ec) {
  info i;
  if (!get_info(p, i, ec))
    return static_cast<uintmax_t>(-1);
  if (is_dir(i)) {
    ec = make(errc::is_a_directory);
    return static_cast<uintmax_t>(-1);
  }
  return join(i.nFileSizeHigh, i.nFileSizeLow);
}
uintmax_t hard_link_count(const path& p, error_code& ec) {
  info i;
  return get_info(p, i, ec) ? i.nNumberOfLinks : static_cast<uintmax_t>(-1);
}
bool is_empty(const path& p, error_code& ec) {
  info i;
  if (!get_info(p, i, ec))
    return false;
  if (!is_dir(i))
    return !i.nFileSizeHigh && !i.nFileSizeLow;
  directory_iterator it(p, ec);
  return !ec && it == directory_iterator();
}

file_time_type last_write_time(const path& p, error_code& ec) {
  info i;
  return get_info(p, i, ec) ? time_of(i) : file_time_type::min();
}
void last_write_time(const path& p, file_time_type t, error_code& ec) {
  unsigned long long n = t.time_since_epoch().count() / 100 + epoch;
  FILETIME ft;
  ft.dwLowDateTime = static_cast<DWORD>(n);
  ft.dwHighDateTime = static_cast<DWORD>(n >> 32);
  file f(p, FILE_WRITE_ATTRIBUTES);
  check(f && SetFileTime(f.h, nullptr, nullptr, &ft), ec);
}

void permissions(const path& p, perms prms, perm_options opts, error_code& ec) {
  constexpr perms write = perms::owner_write | perms::group_write | perms::others_write;
  bool follow = (opts & perm_options::nofollow) == perm_options(0);
  path to = follow && is_symlink(get_status(p, false, ec)) ? canonical(p, ec) : p;
  if (ec)
    return;
  DWORD a = GetFileAttributesW(to.c_str());
  if (!check(a != INVALID_FILE_ATTRIBUTES, ec))
    return;
  bool named = (prms & write) != perms::none;
  bool replace = (opts & perm_options::replace) != perm_options(0);
  if ((opts & perm_options::add) != perm_options(0) && !named)
    return;
  if ((opts & perm_options::remove) != perm_options(0)) {
    if (!named)
      return;
    named = false;
  } else if (!replace && !named) {
    return;
  }
  DWORD now = named ? a & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY) : a | FILE_ATTRIBUTE_READONLY;
  if (now != a)
    check(SetFileAttributesW(to.c_str(), now ? now : FILE_ATTRIBUTE_NORMAL), ec);
}

bool create_directory(const path& p, error_code& ec) {
  if (check(CreateDirectoryW(p.c_str(), nullptr), ec))
    return true;
  error_code other;
  if (ec.value() == ERROR_ALREADY_EXISTS && is_directory(status(p, other)))
    ec.clear();
  return false;
}

void create_hard_link(const path& target, const path& to, error_code& ec) {
  check(CreateHardLinkW(to.c_str(), target.c_str(), nullptr), ec);
}
namespace {
void make_symlink(const path& target, const path& to, DWORD flags, error_code& ec) {
  // Older versions do not know the flag for the developer mode.
  if (!check(CreateSymbolicLinkW(to.c_str(), target.c_str(),
                                 flags | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE), ec) &&
      ec.value() == ERROR_INVALID_PARAMETER)
    check(CreateSymbolicLinkW(to.c_str(), target.c_str(), flags), ec);
}
}
void create_symlink(const path& target, const path& to, error_code& ec) {
  make_symlink(target, to, 0, ec);
}
void create_directory_symlink(const path& target, const path& to, error_code& ec) {
  make_symlink(target, to, SYMBOLIC_LINK_FLAG_DIRECTORY, ec);
}
path read_symlink(const path& p, error_code& ec) {
  // REPARSE_DATA_BUFFER: offsets and lengths are in bytes, from the end of it.
  struct reparse {
    DWORD tag;
    WORD size, reserved, name_at, name_size, shown_at, shown_size;
  };
  alignas(reparse) char buf[MAXIMUM_REPARSE_DATA_BUFFER_SIZE];
  file f(p, FILE_READ_ATTRIBUTES, false);
  DWORD n;
  if (!check(f && DeviceIoControl(f.h, FSCTL_GET_REPARSE_POINT, nullptr, 0, buf, sizeof buf, &n, nullptr), ec))
    return path();
  const reparse& r = *reinterpret_cast<reparse*>(buf);
  bool link = r.tag == static_cast<DWORD>(IO_REPARSE_TAG_SYMLINK);
  if (!link && r.tag != static_cast<DWORD>(IO_REPARSE_TAG_MOUNT_POINT)) {
    ec = make(errc::invalid_argument);
    return path();
  }
  const char* text = buf + sizeof r + (link ? 4 : 0);  // a link has flags
  bool shown = r.shown_size != 0;
  wstring name((shown ? r.shown_size : r.name_size) / 2, L'\0');
  memcpy(&name[0], text + (shown ? r.shown_at : r.name_at), name.size() * 2);
  if (!shown && name.compare(0, 4, L"\\??\\") == 0)
    name.erase(0, 4);
  return path(__ac::move(name));
}

bool remove(const path& p, error_code& ec) {
  DWORD a = GetFileAttributesW(p.c_str());
  if (!check(a != INVALID_FILE_ATTRIBUTES, ec)) {
    if (is_absent(ec))
      ec.clear();
    return false;
  }
  // POSIX does not ask whether the file itself can be written.
  bool fixed = a & FILE_ATTRIBUTE_READONLY;
  if (fixed)
    SetFileAttributesW(p.c_str(), a & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
  if (check(a & FILE_ATTRIBUTE_DIRECTORY ? RemoveDirectoryW(p.c_str()) : DeleteFileW(p.c_str()), ec))
    return true;
  if (fixed)
    SetFileAttributesW(p.c_str(), a);
  return false;
}
void rename(const path& from, const path& to, error_code& ec) {
  check(MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING), ec);
}
void resize_file(const path& p, uintmax_t size, error_code& ec) {
  file f(p, GENERIC_WRITE);
  LARGE_INTEGER at;
  at.QuadPart = static_cast<long long>(size);
  check(f && SetFilePointerEx(f.h, at, nullptr, FILE_BEGIN) && SetEndOfFile(f.h), ec);
}
space_info space(const path& p, error_code& ec) {
  ULARGE_INTEGER available, capacity, free;
  path dir = is_directory(status(p, ec)) || ec ? p : absolute(p, ec).parent_path();
  uintmax_t none = static_cast<uintmax_t>(-1);
  if (ec || !check(GetDiskFreeSpaceExW(dir.c_str(), &available, &capacity, &free), ec))
    return {none, none, none};
  return {capacity.QuadPart, free.QuadPart, available.QuadPart};
}
path temp_directory_path(error_code& ec) {
  path p = get_path([](wchar_t* s, DWORD n) { return GetTempPathW(n, s); }, ec);
  if (!ec && !is_directory(status(p, ec))) {
    if (!ec)
      ec = make(errc::not_a_directory);
    return path();
  }
  return p;
}

bool copy_file(const path& from, const path& to, copy_options options, error_code& ec) {
  info in, out;
  if (!get_info(from, in, ec))
    return false;
  if (is_dir(in)) {
    ec = make(errc::not_supported);
    return false;
  }
  error_code absent;
  if (get_info(to, out, absent)) {
    if (is_dir(out) || is_same(in, out)) {
      ec = make(errc::file_exists);
      return false;
    }
    if (has(options, copy_options::skip_existing))
      return false;
    if (has(options, copy_options::update_existing)) {
      if (!(time_of(in) > time_of(out)))
        return false;
    } else if (!has(options, copy_options::overwrite_existing)) {
      ec = make(errc::file_exists);
      return false;
    }
  }
  return check(CopyFileW(from.c_str(), to.c_str(), FALSE), ec);
}

namespace {
// An open directory.
struct dir_stream {
  HANDLE dir = INVALID_HANDLE_VALUE;
  WIN32_FIND_DATAW data;
  bool first = true;                // data is the first entry
  bool denied = false;              // why it is not open

  bool open(const path& p, error_code& ec) {
    if (p.empty()) {
      ec = make(errc::no_such_file_or_directory);
      return false;
    }
    dir = FindFirstFileW((p / L"*").c_str(), &data);
    if (dir != INVALID_HANDLE_VALUE)
      return true;
    ec = last_error();
    denied = ec.value() == ERROR_ACCESS_DENIED;
    return false;
  }
  // The next name but "." and "..", or null at the end.
  const wchar_t* next(error_code& ec) {
    for (;;) {
      if (!first && !FindNextFileW(dir, &data)) {
        if (GetLastError() != ERROR_NO_MORE_FILES)
          ec = last_error();
        return nullptr;
      }
      first = false;
      const wchar_t* n = data.cFileName;
      if (!(n[0] == '.' && (!n[1] || (n[1] == '.' && !n[2]))))
        return n;
    }
  }
  void close() { FindClose(dir); }
};
}
