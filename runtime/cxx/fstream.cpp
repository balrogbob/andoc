// The files under basic_filebuf.
#include <cerrno>
#include <cstdlib>
#include <cwchar>
#include <fcntl.h>
#include <fstream>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace std { inline namespace __ac {

namespace __detail {

#ifdef _WIN32
// Without ios_base::binary the C library turns "\n" into "\r\n" and back. Such
// a file has this bit set in its number.
constexpr int text = 1 << 30;
namespace {
int open_file(const char* name, int flags) { return _open(name, flags, _S_IREAD | _S_IWRITE); }
int open_file(const wchar_t* name, int flags) { return _wopen(name, flags, _S_IREAD | _S_IWRITE); }
long long seek(int fd, long long off, int whence) { return _lseeki64(fd & ~text, off, whence); }
int close_file(int fd) { return _close(fd & ~text); }
// The system's calls take an int.
ptrdiff_t read_some(int fd, char* s, size_t n) { return _read(fd & ~text, s, n < 1 << 30 ? n : 1 << 30); }
ptrdiff_t write_some(int fd, const char* s, size_t n) { return _write(fd & ~text, s, n < 1 << 30 ? n : 1 << 30); }
}
#else
namespace {
int open_file(const char* name, int flags) { return ::open(name, flags | O_CLOEXEC, 0666); }
off_t seek(int fd, long long off, int whence) { return lseek(fd, off, whence); }
int close_file(int fd) { return ::close(fd); }
ptrdiff_t read_some(int fd, char* s, size_t n) { return ::read(fd, s, n); }
ptrdiff_t write_some(int fd, const char* s, size_t n) { return ::write(fd, s, n); }
}
#endif

template<class Name> static int open_as(const Name* name, unsigned mode) noexcept {
  constexpr unsigned in = ios_base::in, out = ios_base::out, trunc = ios_base::trunc,
                     app = ios_base::app;
  int flags;
  // The combinations the standard allows, as fopen's modes.
  switch (mode & (in | out | trunc | app)) {
  case in: flags = O_RDONLY; break;
  case out: case out | trunc: flags = O_WRONLY | O_CREAT | O_TRUNC; break;
  case app: case out | app: flags = O_WRONLY | O_CREAT | O_APPEND; break;
  case in | out: flags = O_RDWR; break;
  case in | out | trunc: flags = O_RDWR | O_CREAT | O_TRUNC; break;
  case in | app: case in | out | app: flags = O_RDWR | O_CREAT | O_APPEND; break;
  default:
    errno = EINVAL;
    return -1;
  }
#ifdef _WIN32
  bool binary = mode & ios_base::binary;
  flags |= _O_NOINHERIT | (binary ? _O_BINARY : _O_TEXT);
#endif
  int fd = open_file(name, flags);
  if (fd >= 0 && (mode & ios_base::ate) && seek(fd, 0, SEEK_END) < 0) {
    close_file(fd);
    return -1;
  }
#ifdef _WIN32
  if (fd >= 0 && !binary)
    fd |= text;
#endif
  return fd;
}
int __file_open(const char* name, unsigned mode) noexcept { return open_as(name, mode); }
#ifdef _WIN32
int __file_open(const wchar_t* name, unsigned mode) noexcept { return open_as(name, mode); }
#endif

int __file_close(int fd) noexcept { return close_file(fd); }

long long __file_seek(int fd, long long off, int way) noexcept {
  int whence = way == ios_base::beg ? SEEK_SET : way == ios_base::cur ? SEEK_CUR : SEEK_END;
  return seek(fd, off, whence);
}

long long __file_left(int fd) noexcept {
#ifdef _WIN32
  // Of a text file it is not known how many characters the bytes are.
  long long at = seek(fd, 0, SEEK_CUR), size = _filelengthi64(fd & ~text);
  if (at < 0 || size < 0)
    return 0;
  return size <= at ? -1 : fd & text ? 1 : size - at;
#else
  struct stat st;
  off_t at = lseek(fd, 0, SEEK_CUR);
  if (at < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode))
    return 0;
  return st.st_size > at ? st.st_size - at : -1;
#endif
}

ptrdiff_t __file_read(int fd, char* s, size_t n) noexcept {
  ptrdiff_t r;
  do
    r = read_some(fd, s, n);
  while (r < 0 && errno == EINTR);
  return r;
}

bool __file_write(int fd, const char* s, size_t n) noexcept {
  while (n) {
    ptrdiff_t w = write_some(fd, s, n);
    if (w < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    s += w;
    n -= w;
  }
  return true;
}

// What n characters take in the file.
size_t __file_bytes([[maybe_unused]] int fd, [[maybe_unused]] const char* s, size_t n) noexcept {
  size_t bytes = n;
#ifdef _WIN32
  if (fd & text)
    for (size_t i = 0; i < n; i++)
      bytes += s[i] == '\n';
#endif
  return bytes;
}

// One byte at a time, so that the file is never ahead by part of a character.
ptrdiff_t __file_read(int fd, wchar_t* s, size_t n) noexcept {
  size_t got = 0;
  mbstate_t state = mbstate_t();
  while (got < n) {
    char byte;
    ptrdiff_t r = __file_read(fd, &byte, 1);
    if (r <= 0)
      break;
    size_t k = mbrtowc(s + got, &byte, 1, &state);
    if (k == static_cast<size_t>(-1))
      break;
    if (k != static_cast<size_t>(-2))
      got++;
  }
  return got;
}

bool __file_write(int fd, const wchar_t* s, size_t n) noexcept {
  char buf[512];
  size_t used = 0;
  mbstate_t state = mbstate_t();
  for (size_t i = 0; i < n; i++) {
    size_t k = wcrtomb(buf + used, s[i], &state);
    if (k == static_cast<size_t>(-1))
      return false;
    used += k;
    if (used > sizeof buf - 16) {
      if (!__file_write(fd, buf, used))
        return false;
      used = 0;
    }
  }
  return __file_write(fd, buf, used);
}

size_t __file_bytes(int fd, const wchar_t* s, size_t n) noexcept {
  char buf[16];
  size_t total = 0;
  mbstate_t state = mbstate_t();
  for (size_t i = 0; i < n; i++) {
    size_t k = wcrtomb(buf, s[i], &state);
    total += k == static_cast<size_t>(-1) ? 1 : __file_bytes(fd, buf, k);
  }
  return total;
}

}

template class basic_filebuf<char>;
template class basic_filebuf<wchar_t>;
template class basic_ifstream<char>;
template class basic_ofstream<char>;
template class basic_fstream<char>;

}}
