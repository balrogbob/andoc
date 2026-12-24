// The standard streams, over stdio.
#include <cstdio>
#include <cwchar>
#include <iostream>
#include <new>

namespace std { inline namespace __ac {

namespace {

// A stream buffer without a buffer of its own: stdio has one.
class narrow_buf : public streambuf {
  FILE* f;
  int last = EOF;  // the character taken last, for unget

public:
  explicit narrow_buf(FILE* f) : f(f) {}

protected:
  int_type overflow(int_type c) override {
    if (c == EOF)
      return fflush(f) ? EOF : 0;
    return fputc(c, f);
  }
  streamsize xsputn(const char* s, streamsize n) override { return fwrite(s, 1, n, f); }
  int sync() override { return fflush(f) ? -1 : 0; }
  int_type underflow() override {
    int c = getc(f);
    if (c != EOF)
      ungetc(c, f);
    return c;
  }
  int_type uflow() override { return last = getc(f); }
  int_type pbackfail(int_type c) override {
    if (c == EOF)
      c = last;
    last = EOF;
    return c == EOF ? EOF : ungetc(c, f);
  }
};

// Wide characters go through the byte functions of stdio, so that narrow and
// wide output can share a FILE.
class wide_buf : public wstreambuf {
  FILE* f;
  wint_t ahead = WEOF;  // read but not yet taken
  wint_t last = WEOF;

  wint_t read() {
    mbstate_t state = mbstate_t();
    for (int c; (c = getc(f)) != EOF;) {
      char byte = static_cast<char>(c);
      wchar_t w;
      size_t n = mbrtowc(&w, &byte, 1, &state);
      if (n == static_cast<size_t>(-1))
        break;
      if (n != static_cast<size_t>(-2))
        return w;
    }
    return WEOF;
  }

public:
  explicit wide_buf(FILE* f) : f(f) {}

protected:
  int_type overflow(int_type c) override {
    if (c == WEOF)
      return fflush(f) ? WEOF : 0;
    char bytes[16];
    mbstate_t state = mbstate_t();
    size_t n = wcrtomb(bytes, static_cast<wchar_t>(c), &state);
    if (n == static_cast<size_t>(-1) || fwrite(bytes, 1, n, f) != n)
      return WEOF;
    return c;
  }
  int sync() override { return fflush(f) ? -1 : 0; }
  int_type underflow() override {
    if (ahead == WEOF)
      ahead = read();
    return ahead;
  }
  int_type uflow() override {
    last = underflow();
    ahead = WEOF;
    return last;
  }
  int_type pbackfail(int_type c) override {
    if (c == WEOF)
      c = last;
    if (ahead != WEOF)
      return WEOF;
    last = WEOF;
    return ahead = c;
  }
};

}

}}

// The streams are constructed in place before the program's own static objects
// and are never destroyed, so that they work at any time.
// Each object is defined as raw storage under the mangled name of the stream.
#define STORAGE(type, name, mangled) \
  alignas(std::type) unsigned char name##_storage[sizeof(std::type)] __asm__(mangled);
STORAGE(istream, cin, "_ZNSt4__ac3cinE")
STORAGE(ostream, cout, "_ZNSt4__ac4coutE")
STORAGE(ostream, cerr, "_ZNSt4__ac4cerrE")
STORAGE(ostream, clog, "_ZNSt4__ac4clogE")
STORAGE(wistream, wcin, "_ZNSt4__ac4wcinE")
STORAGE(wostream, wcout, "_ZNSt4__ac5wcoutE")
STORAGE(wostream, wcerr, "_ZNSt4__ac5wcerrE")
STORAGE(wostream, wclog, "_ZNSt4__ac5wclogE")

namespace std { inline namespace __ac {
namespace {
struct streams {
  alignas(narrow_buf) unsigned char in_[sizeof(narrow_buf)];
  alignas(narrow_buf) unsigned char out_[sizeof(narrow_buf)];
  alignas(narrow_buf) unsigned char err_[sizeof(narrow_buf)];
  alignas(wide_buf) unsigned char win_[sizeof(wide_buf)];
  alignas(wide_buf) unsigned char wout_[sizeof(wide_buf)];
  alignas(wide_buf) unsigned char werr_[sizeof(wide_buf)];

  streams() {
    auto* in = ::new (in_) narrow_buf(stdin);
    auto* out = ::new (out_) narrow_buf(stdout);
    auto* err = ::new (err_) narrow_buf(stderr);
    ::new (&cin) istream(in);
    ::new (&cout) ostream(out);
    ::new (&cerr) ostream(err);
    ::new (&clog) ostream(err);
    cin.tie(&cout);
    cerr.tie(&cout);
    cerr.setf(ios_base::unitbuf);
    auto* win = ::new (win_) wide_buf(stdin);
    auto* wout = ::new (wout_) wide_buf(stdout);
    auto* werr = ::new (werr_) wide_buf(stderr);
    ::new (&wcin) wistream(win);
    ::new (&wcout) wostream(wout);
    ::new (&wcerr) wostream(werr);
    ::new (&wclog) wostream(werr);
    wcin.tie(&wcout);
    wcerr.tie(&wcout);
    wcerr.setf(ios_base::unitbuf);
  }
  ~streams() {
    cout.flush();
    clog.flush();
    wcout.flush();
    wclog.flush();
  }
};
streams standard_streams __attribute__((init_priority(101)));
bool synchronized = true;
}

// The streams always go through stdio, which buffers; only the answer changes.
bool ios_base::sync_with_stdio(bool sync) {
  bool old = synchronized;
  synchronized = sync;
  return old;
}

}}
