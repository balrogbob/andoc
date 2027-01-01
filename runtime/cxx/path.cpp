// filesystem::path: the parts of a path, without touching the files.
#include <filesystem>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace std { inline namespace __ac { namespace filesystem {

namespace {
using str = __path::__string;
using view = __path::__view;
using chr = __path::__char;
constexpr size_t npos = str::npos;
constexpr chr separator = path::preferred_separator;

bool sep(chr c) { return __path::__is_sep(c); }
size_t find_sep(view s, size_t i) {
  for (; i < s.size(); i++)
    if (sep(s[i]))
      return i;
  return npos;
}
size_t skip_seps(view s, size_t i) {
  while (i < s.size() && sep(s[i]))
    i++;
  return i;
}

// The root name: a drive, or the server of \\server\share, or the prefix of
// \\?\ and \\.\. POSIX has none, but on Windows its functions give and take
// "C:/name".
#ifdef _WIN32
size_t root_name_end(view s) {
  size_t n = s.size();
  if (n >= 2 && s[1] == L':' && ((s[0] | 32) >= L'a' && (s[0] | 32) <= L'z'))
    return 2;
  if (n < 3 || !sep(s[0]))
    return 0;
  if (n >= 4 && sep(s[3]) && (n == 4 || !sep(s[4])) &&
      ((sep(s[1]) && (s[2] == L'?' || s[2] == L'.')) || (s[1] == L'?' && s[2] == L'?')))
    return 3;
  if (sep(s[1]) && !sep(s[2])) {
    size_t i = find_sep(s, 3);
    return i == npos ? n : i;
  }
  return 0;
}
#elif defined(__ANDOC_WINDOWS__)
size_t root_name_end(view s) {
  bool drive = s.size() >= 3 && s[1] == ':' && s[2] == '/' && (s[0] | 32) >= 'a' && (s[0] | 32) <= 'z';
  return drive ? 2 : 0;
}
#else
constexpr size_t root_name_end(view) { return 0; }
#endif
size_t root_end(view s) { return skip_seps(s, root_name_end(s)); }

// Where the last name starts: the path's length if it ends with a slash.
size_t name_start(view s) {
  size_t i = s.size(), first = root_name_end(s);
  while (i > first && !sep(s[i - 1]))
    i--;
  return i;
}
// Where the extension of the last name starts, or the end.
size_t ext_start(view s) {
  size_t first = name_start(s), dot = s.rfind('.');
  if (dot == npos || dot <= first || (s.size() - first == 2 && s[first] == '.' && dot == first + 1))
    return s.size();
  return dot;
}
}

#ifdef __ANDOC_WINDOWS__
size_t path::__root_name_size() const noexcept { return root_name_end(__s); }
#endif
#ifdef _WIN32
namespace __path {
__string __widen(string_view s, bool utf8) {
  UINT page = utf8 ? CP_UTF8 : CP_ACP;
  int size = static_cast<int>(s.size()), n = MultiByteToWideChar(page, 0, s.data(), size, nullptr, 0);
  __string out(n, L'\0');
  MultiByteToWideChar(page, 0, s.data(), size, &out[0], n);
  return out;
}
std::string __narrow(__view s, bool utf8) {
  UINT page = utf8 ? CP_UTF8 : CP_ACP;
  int size = static_cast<int>(s.size());
  int n = WideCharToMultiByte(page, 0, s.data(), size, nullptr, 0, nullptr, nullptr);
  std::string out(n, '\0');
  WideCharToMultiByte(page, 0, s.data(), size, &out[0], n, nullptr, nullptr);
  return out;
}
}
wstring path::generic_wstring() const {
  std::wstring s = __s;
  for (wchar_t& c : s)
    if (c == L'\\')
      c = L'/';
  return s;
}
#endif

path& path::make_preferred() {
#ifdef _WIN32
  for (wchar_t& c : __s)
    if (c == L'/')
      c = separator;
#endif
  return *this;
}

void path::__add_name(view name) {
  // "C:" and a name are a name in the drive's current directory.
  size_t n = __s.size();
  if (n && !sep(__s.back()) && !(n == 2 && root_name_end(__s) == 2))
    __s.push_back(separator);
  __s.append(name.data(), name.size());
}

path& path::operator/=(const path& p) {
  size_t name = root_name_end(p.__s);
  if (p.is_absolute() || (name && p.root_name() != root_name()))
    return *this = p;
  if (p.has_root_directory()) {       // on the same drive
    __s.erase(root_name_end(__s));
    __s.append(p.__s, name, npos);
  } else {
    __add_name(view(p.__s).substr(name));
  }
  return *this;
}

path& path::remove_filename() {
  __s.erase(name_start(__s));
  return *this;
}
path& path::replace_filename(const path& name) {
  remove_filename();
  return *this /= name;
}
path& path::replace_extension(const path& ext) {
  __s.erase(ext_start(__s));
  if (!ext.empty()) {
    if (ext.__s[0] != '.')
      __s.push_back('.');
    __s += ext.__s;
  }
  return *this;
}

path path::root_name() const { return path(__s.substr(0, root_name_end(__s))); }
path path::root_directory() const {
  return has_root_directory() ? path(__s.substr(root_name_end(__s), 1)) : path();
}
path path::root_path() const {
  return path(__s.substr(0, root_name_end(__s) + has_root_directory()));
}
path path::relative_path() const { return path(__s.substr(root_end(__s))); }
path path::parent_path() const {
  size_t root = root_end(__s);
  if (root == __s.size())
    return *this;
  size_t end = name_start(__s);
  while (end > root && sep(__s[end - 1]))
    end--;
  return path(__s.substr(0, end));
}
path path::filename() const { return path(__s.substr(name_start(__s))); }
path path::stem() const {
  size_t first = name_start(__s);
  return path(__s.substr(first, ext_start(__s) - first));
}
path path::extension() const { return path(__s.substr(ext_start(__s))); }

int path::compare(const path& p) const noexcept {
  size_t i = root_name_end(__s), j = root_name_end(p.__s);
  if (int c = view(__s).substr(0, i).compare(view(p.__s).substr(0, j)))
    return c;
  bool a = has_root_directory(), b = p.has_root_directory();
  if (a != b)
    return a ? 1 : -1;
  // Element by element: a slash sorts before every other character, and
  // several of them count as one.
  i = root_end(__s), j = root_end(p.__s);
  while (i < __s.size() && j < p.__s.size()) {
    chr x = __s[i], y = p.__s[j];
    if (sep(x) && sep(y)) {
      i = skip_seps(__s, i);
      j = skip_seps(p.__s, j);
      continue;
    }
    if (x != y) {
      if (sep(x))
        return -1;
      if (sep(y))
        return 1;
      return char_traits<chr>::lt(x, y) ? -1 : 1;
    }
    i++;
    j++;
  }
  return (i < __s.size()) - (j < p.__s.size());
}

size_t hash_value(const path& p) noexcept {
  size_t h = 0;
  for (const path& e : p) {
    chr slash = '/';
    bool is_root = e.native().size() == 1 && sep(e.native()[0]);
    h = __detail::__hash_bytes(is_root ? &slash : e.c_str(), e.native().size() * sizeof(chr), h);
  }
  return h;
}

// Where an element starts: 0 for the root name, the separator after it for the
// root directory. The position of the trailing empty element is that of the last
// separator.
void path::iterator::__load() {
  const string_type& s = __p->__s;
  size_t name = root_name_end(s);
  if (__pos >= s.size())
    __elem.clear();
  else if (__pos < name)
    __elem.__s = s.substr(0, name);
  else if (sep(s[__pos]))
    __pos == name ? void(__elem.__s = s.substr(__pos, 1)) : __elem.clear();
  else {
    size_t end = find_sep(s, __pos);
    __elem.__s = s.substr(__pos, end == npos ? npos : end - __pos);
  }
}

path::iterator& path::iterator::operator++() {
  const string_type& s = __p->__s;
  size_t name = root_name_end(s), i;
  if (__pos < name) {
    i = name;                         // the root directory or a name
  } else if (sep(s[__pos])) {
    i = __pos == name ? root_end(s) : s.size();
  } else {
    i = find_sep(s, __pos);
    if (i != npos) {
      i = skip_seps(s, i);
      if (i == s.size())
        i = s.size() - 1;             // the trailing empty element
    }
  }
  __pos = i < s.size() ? i : s.size() + 1;
  __load();
  return *this;
}

path::iterator& path::iterator::operator--() {
  const string_type& s = __p->__s;
  size_t name = root_name_end(s), root = root_end(s), i = __pos;
  if (i > s.size() && s.size() > root && sep(s.back())) {
    __pos = s.size() - 1;
    __elem.clear();
    return *this;
  }
  if (i > s.size())
    i = s.size();
  while (i > root && sep(s[i - 1]))
    i--;
  if (i > root) {
    while (i > root && !sep(s[i - 1]))
      i--;
    __pos = i;
  } else {
    __pos = root > name && __pos > name ? name : 0;
  }
  __load();
  return *this;
}

path::iterator path::begin() const {
  iterator it;
  it.__p = this;
  it.__pos = __s.empty() ? 1 : 0;
  if (!__s.empty())
    it.__load();
  return it;
}
path::iterator path::end() const {
  iterator it;
  it.__p = this;
  it.__pos = __s.size() + 1;
  return it;
}

path path::lexically_normal() const {
  if (__s.empty())
    return path();
  bool root = has_root_directory(), dir = false;
  path out = root_name().make_preferred();
  if (root)
    out.__s.push_back(separator);
  size_t start = out.__s.size(), fixed = start;  // the root and leading ".." stay
  for (size_t i = root_end(__s); i < __s.size();) {
    size_t end = find_sep(__s, i);
    size_t len = (end == npos ? __s.size() : end) - i;
    view name(__s.data() + i, len);
    bool dot = len == 1 && name[0] == '.', up = len == 2 && name[0] == '.' && name[1] == '.';
    dir = end != npos;
    if (dot) {
      dir = true;
    } else if (up && out.__s.size() > fixed) {
      size_t cut = name_start(out.__s);
      out.__s.erase(cut > fixed ? cut - 1 : fixed);
      dir = true;
    } else if (up) {
      if (!root) {
        out.__add_name(name);
        fixed = out.__s.size();
      }
      dir = end != npos;
    } else {
      out.__add_name(name);
    }
    i = skip_seps(__s, i + len);
  }
  // A trailing slash stays after a name, but not after "..".
  if (dir && out.__s.size() > start && out.filename() != path(".."))
    out.__s.push_back(separator);
  if (out.__s.empty())
    out.__s.push_back('.');
  return out;
}

path path::lexically_relative(const path& base) const {
  if (is_absolute() != base.is_absolute() || root_name() != base.root_name() ||
      (!has_root_directory() && base.has_root_directory()))
    return path();
  iterator a = begin(), ae = end(), b = base.begin(), be = base.end();
  while (a != ae && b != be && *a == *b) {
    ++a;
    ++b;
  }
  if (a == ae && b == be)
    return path(".");
  ptrdiff_t up = 0;
  for (; b != be; ++b) {
    if (*b == path(".."))
      up--;
    else if (!b->empty() && *b != path("."))
      up++;
  }
  if (up < 0)
    return path();
  if (up == 0 && (a == ae || a->empty()))
    return path(".");
  path out;
  while (up--)
    out.__add_name(path("..").__s);
  for (; a != ae; ++a)
    out /= *a;
  return out;
}

}}}
