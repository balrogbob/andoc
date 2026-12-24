// A larger program: a JSON reader and writer with its own string and vector.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

namespace util {

static long live_objects = 0;

class String {
public:
  String() : String("", 0) {}
  String(const char *s) : String(s, strlen(s)) {}
  String(const char *s, size_t n) : data_(new char[n + 1]), size_(n), cap_(n) {
    memcpy(data_, s, n);
    data_[n] = 0;
    ++live_objects;
  }
  String(const String &o) : String(o.data_, o.size_) {}
  String(String &&o) noexcept : data_(o.data_), size_(o.size_), cap_(o.cap_) {
    o.data_ = nullptr;
    o.size_ = o.cap_ = 0;
    ++live_objects;
  }
  ~String() {
    delete[] data_;
    --live_objects;
  }
  String &operator=(String o) {
    swap(o);
    return *this;
  }
  void swap(String &o) noexcept {
    char *d = data_; data_ = o.data_; o.data_ = d;
    size_t n = size_; size_ = o.size_; o.size_ = n;
    n = cap_; cap_ = o.cap_; o.cap_ = n;
  }
  String &operator+=(char c) {
    reserve(size_ + 1);
    data_[size_++] = c;
    data_[size_] = 0;
    return *this;
  }
  String &operator+=(const String &o) {
    for (char c : o)
      *this += c;
    return *this;
  }
  friend String operator+(String a, const String &b) { return a += b; }
  friend bool operator==(const String &a, const String &b) {
    return a.size_ == b.size_ && !memcmp(a.data_, b.data_, a.size_);
  }
  friend bool operator<(const String &a, const String &b) { return strcmp(a.c_str(), b.c_str()) < 0; }
  char &operator[](size_t i) { return data_[i]; }
  const char &operator[](size_t i) const { return data_[i]; }
  const char *begin() const { return data_; }
  const char *end() const { return data_ + size_; }
  const char *c_str() const { return data_ ? data_ : ""; }
  size_t size() const { return size_; }
  explicit operator bool() const { return size_ != 0; }

private:
  void reserve(size_t n) {
    if (n <= cap_ && data_)
      return;
    cap_ = n * 2 + 8;
    char *d = new char[cap_ + 1];
    if (data_)
      memcpy(d, data_, size_);
    d[size_] = 0;
    delete[] data_;
    data_ = d;
  }
  char *data_;
  size_t size_, cap_;
};

String to_string(double v) {
  char buf[40];
  snprintf(buf, sizeof buf, "%.10g", v);
  return buf;
}

}  // namespace util

namespace json {

using util::String;

enum class Kind : unsigned char { Null, Bool, Number, Text, Array, Object };

class Value;

class Writer {
public:
  virtual ~Writer() = default;
  virtual void put(char c) = 0;
  virtual void put(const String &s) {
    for (char c : s)
      put(c);
  }
};

class StringWriter final : public Writer {
public:
  using Writer::put;
  void put(char c) override { out += c; }
  String take() && { return static_cast<String &&>(out); }
private:
  String out;
};

class CountWriter : public Writer {
public:
  int n = 0;
  void put(char) override { n++; }
  void put(const String &s) override { n += (int)s.size(); }
};

// A growing array of owned pointers.
class Items {
public:
  Items() = default;
  Items(const Items &) = delete;
  Items &operator=(const Items &) = delete;
  ~Items();
  Value *add(Value *v) {
    if (n == cap) {
      cap = cap ? cap * 2 : 2;
      Value **p = new Value *[cap];
      for (int i = 0; i < n; i++)
        p[i] = v_[i];
      delete[] v_;
      v_ = p;
    }
    return v_[n++] = v;
  }
  Value *const *begin() const { return v_; }
  Value *const *end() const { return v_ + n; }
  int size() const { return n; }
  Value &operator[](int i) const { return *v_[i]; }
private:
  Value **v_ = nullptr;
  int n = 0, cap = 0;
};

class Value {
public:
  explicit Value(Kind k) : kind_(k) { ++util::live_objects; }
  virtual ~Value() { --util::live_objects; }
  Kind kind() const { return kind_; }
  virtual void write(Writer &w) const = 0;
  virtual double number() const { return 0; }
  virtual const Value *find(const String &) const { return nullptr; }
  String text() const {
    StringWriter w;
    write(w);
    return static_cast<StringWriter &&>(w).take();
  }
private:
  const Kind kind_;
};

Items::~Items() {
  for (Value *v : *this)
    delete v;
  delete[] v_;
}

struct Null : Value {
  Null() : Value(Kind::Null) {}
  void write(Writer &w) const override { w.put("null"); }
};

struct Bool : Value {
  bool b;
  Bool(bool b) : Value(Kind::Bool), b(b) {}
  void write(Writer &w) const override { w.put(b ? "true" : "false"); }
  double number() const override { return b; }
};

struct Number : Value {
  double d;
  Number(double d) : Value(Kind::Number), d(d) {}
  void write(Writer &w) const override { w.put(util::to_string(d)); }
  double number() const override { return d; }
};

void write_string(Writer &w, const String &s) {
  static const char hex[] = "0123456789abcdef";
  w.put('"');
  for (unsigned char c : s) {
    switch (c) {
    case '"': case '\\': w.put('\\'); w.put(c); break;
    case '\n': w.put("\\n"); break;
    case '\t': w.put("\\t"); break;
    default:
      if (c < 0x20) {
        w.put("\\u00");
        w.put(hex[c >> 4]);
        w.put(hex[c & 15]);
      } else {
        w.put((char)c);
      }
    }
  }
  w.put('"');
}

struct Text : Value {
  String s;
  Text(String s) : Value(Kind::Text), s(static_cast<String &&>(s)) {}
  void write(Writer &w) const override { write_string(w, s); }
};

struct Array : Value {
  Items items;
  Array() : Value(Kind::Array) {}
  void write(Writer &w) const override {
    w.put('[');
    const char *sep = "";
    for (const Value *v : items) {
      w.put(sep);
      v->write(w);
      sep = ",";
    }
    w.put(']');
  }
  double number() const override {
    double sum = 0;
    for (auto *v : items)
      sum += v->number();
    return sum;
  }
};

struct Object : Value {
  struct Member {
    String name;
    Value *value;
    Member *next;
    ~Member() { delete value; }
  };
  Member *first = nullptr, **last = &first;
  Object() : Value(Kind::Object) {}
  ~Object() override {
    for (Member *m = first, *n; m; m = n) {
      n = m->next;
      delete m;
    }
  }
  void add(String name, Value *v) {
    *last = new Member{static_cast<String &&>(name), v, nullptr};
    last = &(*last)->next;
  }
  const Value *find(const String &name) const override {
    for (auto m = first; m; m = m->next)
      if (m->name == name)
        return m->value;
    return nullptr;
  }
  void write(Writer &w) const override {
    w.put('{');
    for (auto m = first; m; m = m->next) {
      if (m != first)
        w.put(',');
      write_string(w, m->name);
      w.put(':');
      m->value->write(w);
    }
    w.put('}');
  }
};

class Parser {
public:
  explicit Parser(const char *s) : p(s), start(s) {}
  Value *parse() {
    Value *v = value();
    space();
    if (v && *p)
      fail("text after the value");
    if (error_) {
      delete v;
      return nullptr;
    }
    return v;
  }
  const char *error() const { return error_; }
  int at() const { return error_at; }
private:
  const char *p, *const start;
  const char *error_ = nullptr;
  int error_at = 0;

  void fail(const char *msg) {
    if (!error_) {
      error_ = msg;
      error_at = int(p - start);
    }
  }
  void space() { while (*p == ' ' || *p == '\n' || *p == '\t') ++p; }
  bool eat(char c) { return space(), *p == c && ++p; }
  bool word(const char *w) {
    size_t n = strlen(w);
    if (strncmp(p, w, n))
      return false;
    p += n;
    return true;
  }
  String string() {
    String s;
    if (!eat('"')) {
      fail("expected a string");
      return s;
    }
    while (*p && *p != '"') {
      char c = *p++;
      if (c == '\\')
        switch (c = *p++) {
        case 'n': c = '\n'; break;
        case 't': c = '\t'; break;
        case 'u': c = (char)strtol(String(p, 4).c_str(), nullptr, 16); p += 4; break;
        }
      s += c;
    }
    if (*p)
      ++p;
    else
      fail("unterminated string");
    return s;
  }
  Value *value() {
    space();
    switch (*p) {
    case '{': {
      ++p;
      auto *o = new Object;
      if (eat('}'))
        return o;
      do {
        String name = string();
        if (!eat(':'))
          fail("expected ':'");
        if (error_)
          return o;
        o->add(name, value());
      } while (eat(','));
      if (!eat('}'))
        fail("expected '}'");
      return o;
    }
    case '[': {
      ++p;
      Array *a = new Array();
      if (!eat(']')) {
        do
          a->items.add(value());
        while (eat(','));
        if (!eat(']'))
          fail("expected ']'");
      }
      return a;
    }
    case '"': return new Text(string());
    case 't': if (word("true")) return new Bool(true); break;
    case 'f': if (word("false")) return new Bool(false); break;
    case 'n': if (word("null")) return new Null; break;
    default: {
      char *end;
      double d = strtod(p, &end);
      if (end != p) {
        p = end;
        return new Number(d);
      }
    }
    }
    fail("expected a value");
    return new Null;
  }
};

const Value &operator/(const Value &v, const char *name) {
  static Null none;
  const Value *f = v.find(name);
  return f ? *f : none;
}

}  // namespace json

using namespace json;

static const char *docs[] = {
  "{\"name\": \"andoc\", \"version\": [0, 4, 6], \"nested\": {\"a\": {\"b\": 2.5}}, \"ok\": true}",
  "[1, 2.25, -3e2, null, false, \"a\\n\\\"b\\\"\\u0001\", [], {}]",
  "{\"x\": 1,}", "[1 2]", "\"abc", "nul", "  12 13",
};

int main() {
  for (const char *d : docs) {
    Parser p(d);
    if (Value *v = p.parse()) {
      CountWriter cw;
      v->write(cw);
      printf("%s\n  %d chars, kind %d, number %g\n", v->text().c_str(), cw.n, static_cast<int>(v->kind()), v->number());
      const Value &b = *v / "nested" / "a" / "b";
      if (b.kind() == Kind::Number)
        printf("  b = %g\n", dynamic_cast<const Number &>(b).d);
      delete v;
    } else {
      printf("error at %d: %s\n", p.at(), p.error());
    }
  }
  String s = String("a") + "b" + util::to_string(1.5);
  s[0] = 'A';
  if (s && !(s < "A"))
    printf("%s %zu\n", s.c_str(), s.size());
  printf("%ld live\n", util::live_objects);
}
