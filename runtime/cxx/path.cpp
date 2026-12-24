// filesystem::path: the parts of a POSIX path, without touching the files.
#include <filesystem>

namespace std { inline namespace __ac { namespace filesystem {

namespace {
constexpr size_t npos = string::npos;

// Where the last name starts: the path's length if it ends with a slash.
size_t name_start(const string& s) {
  size_t i = s.rfind('/');
  return i == npos ? 0 : i + 1;
}
// Where the extension of the last name starts, or the end.
size_t ext_start(const string& s) {
  size_t first = name_start(s), dot = s.rfind('.');
  if (dot == npos || dot <= first || (s.size() - first == 2 && s[first] == '.' && dot == first + 1))
    return s.size();
  return dot;
}
size_t root_end(const string& s) {
  size_t i = 0;
  while (i < s.size() && s[i] == '/')
    i++;
  return i;
}
}

path& path::operator/=(const path& p) {
  if (p.is_absolute())
    return *this = p;
  if (!__s.empty() && __s.back() != '/')
    __s.push_back('/');
  __s += p.__s;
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

path path::relative_path() const { return path(__s.substr(root_end(__s))); }
path path::parent_path() const {
  size_t root = root_end(__s);
  if (root == __s.size())
    return *this;
  size_t end = name_start(__s);
  while (end > root && __s[end - 1] == '/')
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
  bool a = has_root_directory(), b = p.has_root_directory();
  if (a != b)
    return a ? 1 : -1;
  // Element by element: a slash sorts before every other character, and
  // several of them count as one.
  size_t i = root_end(__s), j = root_end(p.__s);
  while (i < __s.size() && j < p.__s.size()) {
    char x = __s[i], y = p.__s[j];
    if (x == '/' && y == '/') {
      while (i < __s.size() && __s[i] == '/')
        i++;
      while (j < p.__s.size() && p.__s[j] == '/')
        j++;
      continue;
    }
    if (x != y) {
      if (x == '/')
        return -1;
      if (y == '/')
        return 1;
      return static_cast<unsigned char>(x) < static_cast<unsigned char>(y) ? -1 : 1;
    }
    i++;
    j++;
  }
  return (i < __s.size()) - (j < p.__s.size());
}

size_t hash_value(const path& p) noexcept {
  size_t h = 0;
  for (const path& e : p)
    h = __detail::__hash_bytes(e.c_str(), e.native().size(), h);
  return h;
}

void path::iterator::__load() {
  const string_type& s = __p->__s;
  if (__pos >= s.size()) {
    __elem.clear();
    return;
  }
  if (__pos == 0 && s[0] == '/') {
    __elem.__s = "/";
    return;
  }
  size_t end = s.find('/', __pos);
  __elem.__s = s.substr(__pos, end == npos ? npos : end - __pos);
}

// The position of the trailing empty element is that of the last slash.
path::iterator& path::iterator::operator++() {
  const string_type& s = __p->__s;
  size_t i = __pos;
  if (s[i] == '/') {
    if (i == 0) {
      i = root_end(s);
      __pos = i < s.size() ? i : s.size() + 1;
    } else {
      __pos = s.size() + 1;  // past the trailing empty element
    }
  } else {
    i = s.find('/', i);
    if (i == npos) {
      __pos = s.size() + 1;
    } else {
      size_t next = i;
      while (next < s.size() && s[next] == '/')
        next++;
      __pos = next < s.size() ? next : s.size() - 1;
    }
  }
  if (__pos > s.size())
    __elem.clear();
  else
    __load();
  if (__pos < s.size() && __pos && s[__pos] == '/')
    __elem.clear();
  return *this;
}

path::iterator& path::iterator::operator--() {
  const string_type& s = __p->__s;
  size_t root = root_end(s), i = __pos;
  if (i > s.size() && s.size() > root && s.back() == '/') {
    __pos = s.size() - 1;
    __elem.clear();
    return *this;
  }
  if (i > s.size())
    i = s.size();
  while (i > root && s[i - 1] == '/')
    i--;
  if (i == root && s[0] == '/' && (__pos <= root || root == s.size())) {
    __pos = 0;
  } else {
    while (i > root && s[i - 1] != '/')
      i--;
    __pos = i;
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
  path out(root ? "/" : "");
  size_t fixed = out.__s.size();  // the root and leading ".." stay
  for (size_t i = root_end(__s); i < __s.size();) {
    size_t end = __s.find('/', i);
    size_t len = (end == npos ? __s.size() : end) - i;
    string_view name(__s.data() + i, len);
    dir = end != npos;
    if (name == ".") {
      dir = true;
    } else if (name == ".." && out.__s.size() > fixed) {
      size_t cut = out.__s.rfind('/');
      out.__s.erase(cut == npos || cut < fixed ? fixed : cut);
      dir = true;
    } else if (name == "..") {
      if (!root) {
        out /= path(name);
        fixed = out.__s.size();
      }
      dir = end != npos;
    } else {
      out /= path(name);
    }
    for (i += len; i < __s.size() && __s[i] == '/';)
      i++;
  }
  // A trailing slash stays after a name, but not after "..".
  if (dir && out.__s.size() > (root ? 1 : 0) && out.filename().__s != "..")
    out.__s.push_back('/');
  if (out.__s.empty())
    out.__s = ".";
  return out;
}

path path::lexically_relative(const path& base) const {
  if (is_absolute() != base.is_absolute())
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
    if (b->__s == "..")
      up--;
    else if (!b->__s.empty() && b->__s != ".")
      up++;
  }
  if (up < 0)
    return path();
  if (up == 0 && (a == ae || a->empty()))
    return path(".");
  path out;
  while (up--)
    out /= path("..");
  for (; a != ae; ++a)
    out /= *a;
  return out;
}

}}}
