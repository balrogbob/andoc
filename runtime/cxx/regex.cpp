// The regular expression engine: a pattern is compiled to instructions for a
// backtracking machine whose stack is on the heap.
#include <cstdlib>
#include <cwctype>
#include <regex>

namespace std { inline namespace __ac {

namespace rc = regex_constants;

namespace {
[[noreturn]] void error(rc::error_type e) {
#if defined(__cpp_exceptions)
  throw regex_error(e);
#else
  (void)e;
  abort();
#endif
}
const char* message(rc::error_type e) {
  static const char* const text[] = {
      "regex: invalid collating element", "regex: invalid character class",
      "regex: invalid escape", "regex: invalid back reference", "regex: unmatched [",
      "regex: unmatched parenthesis", "regex: unmatched brace", "regex: invalid repeat count",
      "regex: invalid range", "regex: out of memory", "regex: nothing to repeat",
      "regex: too complex", "regex: too deeply nested"};
  return text[e];
}

enum Op : unsigned char {
  CHAR, ANY, SET, BOL, EOL, WORDB, NWORDB, SAVE, JMP, SPLIT, BACKREF, LOOK, MARK, CHECK,
  CLEAR, MATCH
};
struct Inst {
  Op op;
  int a, b;  // jumps are relative to the instruction
};

enum Class : unsigned {
  c_alnum = 1, c_alpha = 2, c_blank = 4, c_cntrl = 8, c_digit = 16, c_graph = 32,
  c_lower = 64, c_print = 128, c_punct = 256, c_space = 512, c_upper = 1024,
  c_xdigit = 2048, c_word = 4096
};
bool in_class(unsigned classes, wint_t c) {
  return ((classes & c_alnum) && iswalnum(c)) || ((classes & c_alpha) && iswalpha(c)) ||
         ((classes & c_blank) && iswblank(c)) || ((classes & c_cntrl) && iswcntrl(c)) ||
         ((classes & c_digit) && iswdigit(c)) || ((classes & c_graph) && iswgraph(c)) ||
         ((classes & c_lower) && iswlower(c)) || ((classes & c_print) && iswprint(c)) ||
         ((classes & c_punct) && iswpunct(c)) || ((classes & c_space) && iswspace(c)) ||
         ((classes & c_upper) && iswupper(c)) || ((classes & c_xdigit) && iswxdigit(c)) ||
         ((classes & c_word) && (c == '_' || iswalnum(c)));
}

struct Range {
  wint_t lo, hi;
};
struct Set {
  vector<Range> ranges;
  unsigned classes = 0;
  vector<unsigned> outside;  // classes whose complement is included (\D, \S, \W)
  bool negated = false;

  bool in_ranges(wint_t c) const {
    for (const Range& r : ranges)
      if (c >= r.lo && c <= r.hi)
        return true;
    return false;
  }
  bool has(wint_t c, bool icase) const {
    bool hit = in_ranges(c) || in_class(classes, c) ||
               (icase && (in_ranges(towlower(c)) || in_ranges(towupper(c))));
    for (size_t i = 0; !hit && i < outside.size(); i++)
      hit = !in_class(outside[i], c);
    return hit != negated;
  }
};
}

namespace __detail {
struct __regex_program {
  vector<Inst> code;
  vector<Set> sets;
  unsigned groups = 0;
  unsigned marks = 0;
  unsigned flags = 0;
};
}
using __detail::__regex_program;

regex_error::regex_error(rc::error_type code) : runtime_error(message(code)), __code(code) {}
regex_error::~regex_error() {}

namespace {

constexpr size_t max_code = 100000;

template<class C> wint_t unit(C c) {
  if constexpr (sizeof(C) == 1)
    return static_cast<unsigned char>(c);
  else
    return static_cast<wint_t>(c);
}

template<class C>
class Parser {
  __regex_program& prog;
  const C* p;
  const C* end;
  bool ecma, bre, newline_alt, awk;
  int depth = 0;
  unsigned open_groups = 0;  // groups not yet closed, by bit, up to 32
  unsigned max_backref = 0;

  bool more() const { return p != end; }
  wint_t peek(int k = 0) const { return end - p > k ? unit(p[k]) : WEOF; }
  wint_t take() { return unit(*p++); }
  bool eat(wint_t c) {
    if (peek() != c)
      return false;
    ++p;
    return true;
  }
  size_t here() const { return prog.code.size(); }
  void emit(Op op, int a = 0, int b = 0) {
    if (here() >= max_code)
      error(rc::error_space);
    prog.code.push_back({op, a, b});
  }
  void insert(size_t at, Op op, int a = 0, int b = 0) {
    prog.code.insert(prog.code.begin() + at, Inst{op, a, b});
  }

  // The end of a sequence: the input's, "|" or ")".
  bool at_alternative() const {
    wint_t c = peek();
    if (c == WEOF || (newline_alt && c == '\n'))
      return true;
    if (bre)
      return c == '\\' && peek(1) == ')' && depth;
    return c == '|' || (c == ')' && (depth || ecma));
  }
  bool eat_bar() {
    if (newline_alt && eat('\n'))
      return true;
    return !bre && eat('|');
  }

public:
  Parser(__regex_program& prog, const C* first, const C* last)
      : prog(prog), p(first), end(last) {
    unsigned f = prog.flags;
    bre = f & (rc::basic | rc::grep);
    newline_alt = f & (rc::grep | rc::egrep);
    awk = f & rc::awk;
    ecma = !(f & (rc::basic | rc::extended | rc::awk | rc::grep | rc::egrep));
  }

  void run() {
    emit(SAVE, 0);
    disjunction();
    if (more())
      error(rc::error_paren);
    emit(SAVE, 1);
    emit(MATCH);
    if (max_backref > prog.groups)
      error(rc::error_backref);
  }

private:
  void disjunction() {
    if (depth > 200)
      error(rc::error_stack);
    size_t start = here();
    vector<size_t> exits;
    sequence();
    while (eat_bar()) {
      insert(start, SPLIT, 1, static_cast<int>(here() - start) + 2);
      exits.push_back(here());
      emit(JMP);
      start = here();
      sequence();
    }
    for (size_t at : exits)
      prog.code[at].a = static_cast<int>(here() - at);
  }

  void sequence() {
    bool first = true;
    while (!at_alternative()) {
      size_t start = here();
      unsigned groups = prog.groups;
      bool repeatable = term(first);
      first = false;
      quantifiers(start, groups, repeatable);
    }
  }

  // One atom or assertion; false for an assertion.
  bool term(bool first) {
    wint_t c = take();
    switch (c) {
    case '.':
      emit(ANY);
      return true;
    case '[':
      bracket();
      return true;
    case '^':
      if (bre && !first)
        break;
      emit(BOL);
      return false;
    case '$':
      if (bre && !at_alternative())
        break;
      emit(EOL);
      return false;
    case '\\':
      return escape();
    case '(':
      if (bre)
        break;
      if (ecma && eat('?')) {
        if (eat(':')) {
          close_group();
          return true;
        }
        bool negate = peek() == '!';
        if (!eat('=') && !eat('!'))
          error(rc::error_paren);
        size_t at = here();
        emit(LOOK, 0, negate);
        close_group();
        emit(MATCH);
        prog.code[at].a = static_cast<int>(here() - at);
        return false;
      }
      capture();
      return true;
    case ')':
      if (!bre)
        error(rc::error_paren);
      break;
    case '*':
      if (bre && first)
        break;
      error(rc::error_badrepeat);
    case '+':
    case '?':
      if (!bre)
        error(rc::error_badrepeat);
      break;
    case '{':
      if (!bre)
        error(rc::error_badrepeat);
      break;
    default:
      break;
    }
    literal(c);
    return true;
  }

  void literal(wint_t c) {
    if (prog.flags & rc::icase)
      c = towlower(c);
    emit(CHAR, static_cast<int>(c));
  }

  void close_group() {
    depth++;
    disjunction();
    depth--;
    if (bre ? !(eat('\\') && eat(')')) : !eat(')'))
      error(rc::error_paren);
  }
  void capture() {
    if (prog.flags & rc::nosubs) {
      close_group();
      return;
    }
    unsigned n = ++prog.groups;
    emit(SAVE, 2 * n);
    if (n < 32)
      open_groups |= 1u << n;
    close_group();
    if (n < 32)
      open_groups &= ~(1u << n);
    emit(SAVE, 2 * n + 1);
  }

  void add_class(unsigned classes, bool complement) {
    Set s;
    if (complement)
      s.outside.push_back(classes);
    else
      s.classes = classes;
    emit_set(static_cast<Set&&>(s));
  }
  void emit_set(Set&& s) {
    emit(SET, static_cast<int>(prog.sets.size()));
    prog.sets.push_back(static_cast<Set&&>(s));
  }

  wint_t hex(int digits) {
    wint_t v = 0;
    while (digits--) {
      wint_t c = peek();
      if (!iswxdigit(c))
        error(rc::error_escape);
      ++p;
      v = 16 * v + (c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    }
    return v;
  }
  // The escapes that stand for one character, in ECMAScript and awk.
  wint_t character_escape(wint_t c) {
    switch (c) {
    case 'f': return '\f';
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'v': return '\v';
    }
    if (awk) {
      if (c == 'a')
        return '\a';
      if (c == 'b')
        return '\b';
      if (c >= '0' && c <= '7') {
        wint_t v = c - '0';
        for (int i = 0; i < 2 && peek() >= '0' && peek() <= '7'; i++)
          v = 8 * v + take() - '0';
        return v;
      }
      return c;
    }
    if (c == '0' && !iswdigit(peek()))
      return 0;
    if (c == 'c') {
      wint_t l = peek() | 0x20;
      if (l < 'a' || l > 'z')
        error(rc::error_escape);
      return take() % 32;
    }
    if (c == 'x')
      return hex(2);
    if (c == 'u')
      return hex(4);
    if (iswalnum(c))
      error(rc::error_escape);
    return c;
  }
  static unsigned escape_class(wint_t c) {
    switch (c | 0x20) {
    case 'd': return c_digit;
    case 's': return c_space;
    case 'w': return c_word;
    }
    return 0;
  }

  bool escape() {
    if (!more())
      error(rc::error_escape);
    wint_t c = take();
    if (bre) {
      if (c == '(') {
        capture();
        return true;
      }
      if (c == ')' || c == '{' || c == '}')
        error(c == ')' ? rc::error_paren : rc::error_badrepeat);
    }
    if (ecma) {
      if (c == 'b' || c == 'B') {
        emit(c == 'b' ? WORDB : NWORDB);
        return false;
      }
      if (unsigned classes = escape_class(c)) {
        add_class(classes, c < 'a');
        return true;
      }
    }
    if (!awk && c >= '1' && c <= '9') {
      unsigned n = c - '0';
      while (ecma && iswdigit(peek()) && n < 100000)
        n = 10 * n + take() - '0';
      if (!ecma && (n > prog.groups || (n < 32 && (open_groups & (1u << n)))))
        error(rc::error_backref);
      if (n > max_backref)
        max_backref = n;
      emit(BACKREF, static_cast<int>(n));
      return true;
    }
    if (ecma || awk)
      c = character_escape(c);
    else if (iswalnum(c))
      error(rc::error_escape);
    literal(c);
    return true;
  }

  // [:name:], after the "[".
  unsigned named_class() {
    static const char* const names[] = {"alnum", "alpha", "blank", "cntrl", "digit",
                                        "graph", "lower", "print", "punct", "space",
                                        "upper", "xdigit", "w", "d", "s"};
    static const unsigned bits[] = {c_alnum, c_alpha, c_blank, c_cntrl, c_digit,
                                    c_graph, c_lower, c_print, c_punct, c_space,
                                    c_upper, c_xdigit, c_word, c_digit, c_space};
    const C* from = p;
    while (more() && peek() != ':')
      ++p;
    size_t n = p - from;
    if (!eat(':') || !eat(']'))
      error(rc::error_brack);
    for (size_t i = 0; i < sizeof bits / sizeof *bits; i++) {
      size_t k = 0;
      while (k < n && names[i][k] && unit(from[k]) == static_cast<wint_t>(names[i][k]))
        k++;
      if (k == n && !names[i][k]) {
        // With icase, "lower" and "upper" mean any letter.
        if ((prog.flags & rc::icase) && (bits[i] & (c_lower | c_upper)))
          return c_alpha;
        return bits[i];
      }
    }
    error(rc::error_ctype);
  }

  // One member of a bracket expression; false if it was a class, added to s.
  bool member(Set& s, wint_t& out) {
    wint_t c = take();
    if (c == '[' && (peek() == ':' || peek() == '.' || peek() == '=')) {
      wint_t kind = take();
      if (kind == ':') {
        s.classes |= named_class();
        return false;
      }
      // Only single characters collate in the "C" locale.
      if (!more())
        error(rc::error_brack);
      out = take();
      if (!eat(kind) || !eat(']'))
        error(rc::error_collate);
      return true;
    }
    if (c == '\\' && (ecma || awk)) {
      if (!more())
        error(rc::error_escape);
      wint_t e = take();
      if (ecma) {
        if (unsigned classes = escape_class(e)) {
          if (e < 'a')
            s.outside.push_back(classes);
          else
            s.classes |= classes;
          return false;
        }
        if (e == 'b') {
          out = '\b';
          return true;
        }
      }
      out = character_escape(e);
      return true;
    }
    out = c;
    return true;
  }

  void bracket() {
    Set s;
    s.negated = eat('^');
    bool first = true;
    for (;;) {
      if (!more())
        error(rc::error_brack);
      // In POSIX grammars a "]" that comes first is a member.
      if (peek() == ']' && (ecma || !first))
        break;
      first = false;
      wint_t lo, hi;
      bool single = member(s, lo);
      if (peek() == '-' && peek(1) != ']' && peek(1) != WEOF) {
        ++p;
        if (!single || !member(s, hi) || hi < lo)
          error(rc::error_range);
        s.ranges.push_back({lo, hi});
      } else if (single) {
        s.ranges.push_back({lo, lo});
      }
    }
    ++p;
    emit_set(static_cast<Set&&>(s));
  }

  unsigned number() {
    if (!iswdigit(peek()))
      error(rc::error_badbrace);
    unsigned n = 0;
    while (iswdigit(peek())) {
      n = 10 * n + take() - '0';
      if (n > max_code)
        error(rc::error_space);
    }
    return n;
  }

  // Reads the quantifiers after the atom that starts at `start`.
  void quantifiers(size_t start, unsigned groups_before, bool repeatable) {
    for (;;) {
      unsigned min = 0, max = 0;
      bool unbounded = false;
      if (eat('*')) {
        unbounded = true;
      } else if (!bre && eat('+')) {
        min = 1;
        unbounded = true;
      } else if (!bre && eat('?')) {
        max = 1;
      } else if (bre ? peek() == '\\' && peek(1) == '{' : peek() == '{') {
        p += bre ? 2 : 1;
        min = max = number();
        if (eat(',')) {
          if (iswdigit(peek()))
            max = number();
          else
            unbounded = true;
        }
        if ((bre && !eat('\\')) || !eat('}'))
          error(rc::error_brace);
        if (!unbounded && max < min)
          error(rc::error_badbrace);
      } else {
        return;
      }
      if (!repeatable) {
        // A leading "*" of a basic expression after "^" is literal.
        if (bre) {
          literal('*');
          repeatable = true;
          continue;
        }
        error(rc::error_badrepeat);
      }
      bool lazy = ecma && eat('?');
      repeat(start, groups_before, min, max, unbounded, lazy);
      if (ecma)
        repeatable = false;
    }
  }

  void repeat(size_t start, unsigned groups_before, unsigned min, unsigned max, bool unbounded,
              bool lazy) {
    vector<Inst> body(prog.code.begin() + start, prog.code.end());
    prog.code.erase(prog.code.begin() + start, prog.code.end());
    unsigned times = unbounded ? min + 1 : max;
    if (static_cast<size_t>(times) * (body.size() + 4) > max_code)
      error(rc::error_space);
    auto copy = [&] {
      // ECMAScript forgets the captures of the previous round.
      if (ecma && prog.groups != groups_before)
        emit(CLEAR, 2 * (groups_before + 1), 2 * (prog.groups + 1));
      for (const Inst& i : body)
        prog.code.push_back(i);
    };
    for (unsigned i = 0; i < min; i++)
      copy();
    vector<size_t> splits;
    for (unsigned i = min; i < times; i++) {
      splits.push_back(here());
      emit(SPLIT);
      // A round that matches nothing is not taken.
      unsigned mark = prog.marks++;
      emit(MARK, mark);
      copy();
      emit(CHECK, mark);
    }
    if (unbounded)
      emit(JMP, static_cast<int>(splits[0]) - static_cast<int>(here()));
    for (size_t at : splits) {
      int out = static_cast<int>(here() - at);
      prog.code[at].a = lazy ? out : 1;
      prog.code[at].b = lazy ? 1 : out;
    }
  }
};

template<class C>
class Machine {
  const __regex_program& prog;
  const C* first;
  const C* last;
  unsigned flags;
  bool full, longest, icase, multiline;
  const C** caps;
  vector<const C*> marks;

  // What to do on failure: try another branch, or undo a change.
  struct Entry {
    enum { branch, capture, mark } kind;
    int n;
    const C* p;
  };
  vector<Entry> stack;
  size_t steps = 0;
  const C* start = nullptr;
  const C* best_end = nullptr;
  vector<const C*> best;

  bool word(const C* p) const { return in_class(c_word, unit(*p)); }
  bool boundary(const C* p) const {
    bool before = p != first || (flags & rc::match_prev_avail);
    if (!before && (flags & rc::match_not_bow))
      return false;
    if (p == last && (flags & rc::match_not_eow))
      return false;
    return (before && word(p - 1)) != (p != last && word(p));
  }
  static bool newline(C c) { return c == C('\n') || c == C('\r'); }

  void set_capture(int n, const C* value) {
    stack.push_back({Entry::capture, n, caps[n]});
    caps[n] = value;
  }

  // Runs from instruction pc at p until MATCH; `inner` for a lookahead.
  bool run(int pc, const C* p, bool inner) {
    size_t base = stack.size();
    for (;;) {
      // The limit, against exponential patterns, grows with the input.
      if (++steps > 20000000 + 100 * static_cast<size_t>(last - first))
        error(rc::error_complexity);
      const Inst& i = prog.code[pc];
      bool ok = true;
      switch (i.op) {
      case CHAR:
        ok = p != last && (icase ? towlower(unit(*p)) : unit(*p)) == static_cast<wint_t>(i.a);
        if (ok)
          ++p;
        break;
      case ANY:
        ok = p != last && !((flags_ecma()) && newline(*p));
        if (ok)
          ++p;
        break;
      case SET:
        ok = p != last && prog.sets[i.a].has(unit(*p), icase);
        if (ok)
          ++p;
        break;
      case BOL:
        if (p == first && !(flags & rc::match_prev_avail))
          ok = !(flags & rc::match_not_bol);
        else
          ok = multiline && newline(p[-1]);
        break;
      case EOL:
        ok = p == last ? !(flags & rc::match_not_eol) : multiline && newline(*p);
        break;
      case WORDB:
        ok = boundary(p);
        break;
      case NWORDB:
        ok = !boundary(p);
        break;
      case SAVE:
        set_capture(i.a, p);
        break;
      case CLEAR:
        for (int n = i.a; n < i.b; n++)
          set_capture(n, nullptr);
        break;
      case JMP:
        pc += i.a;
        continue;
      case SPLIT:
        stack.push_back({Entry::branch, pc + i.b, p});
        pc += i.a;
        continue;
      case BACKREF: {
        const C* from = caps[2 * i.a];
        const C* to = caps[2 * i.a + 1];
        if (from && to && to >= from) {
          ok = last - p >= to - from;
          for (; ok && from != to; ++from, ++p)
            ok = icase ? towlower(unit(*from)) == towlower(unit(*p)) : *from == *p;
        }
        break;
      }
      case LOOK: {
        vector<const C*> before(caps, caps + 2 * prog.groups + 2);
        size_t depth = stack.size();
        bool found = run(pc + 1, p, true);
        stack.erase(stack.begin() + depth, stack.end());
        ok = found != static_cast<bool>(i.b);
        // A lookahead keeps its captures but none of its branches.
        for (size_t n = 0; n < before.size(); n++) {
          const C* now = caps[n];
          caps[n] = before[n];
          if (ok && !i.b && now != before[n])
            set_capture(static_cast<int>(n), now);
        }
        pc += i.a;
        if (ok)
          continue;
        break;
      }
      case MARK:
        stack.push_back({Entry::mark, i.a, marks[i.a]});
        marks[i.a] = p;
        break;
      case CHECK:
        ok = marks[i.a] != p;
        break;
      case MATCH:
        if (inner)
          return true;
        ok = !(full && p != last) && !((flags & rc::match_not_null) && p == start);
        if (ok && longest) {
          // Remember it and look for a longer one.
          if (!best_end || p > best_end) {
            best_end = p;
            best.assign(caps, caps + 2 * prog.groups + 2);
          }
          ok = p == last;
        }
        if (ok)
          return true;
        break;
      }
      if (ok) {
        ++pc;
        continue;
      }
      for (;;) {
        if (stack.size() == base)
          return false;
        Entry e = stack.back();
        stack.pop_back();
        if (e.kind == Entry::branch) {
          pc = e.n;
          p = e.p;
          break;
        }
        (e.kind == Entry::capture ? caps[e.n] : marks[e.n]) = e.p;
      }
    }
  }
  bool flags_ecma() const {
    return !(prog.flags & (rc::basic | rc::extended | rc::awk | rc::grep | rc::egrep));
  }

public:
  Machine(const __regex_program& prog, const C* first, const C* last, bool full,
          unsigned flags, const C** caps)
      : prog(prog), first(first), last(last), flags(flags), full(full), caps(caps),
        marks(prog.marks, nullptr) {
    icase = prog.flags & rc::icase;
    multiline = prog.flags & rc::multiline;
    longest = !flags_ecma() && !(flags & rc::match_any);
  }

  bool search() {
    // A pattern that starts with a character need only be tried there.
    bool literal = prog.code.size() > 1 && prog.code[1].op == CHAR && !icase;
    for (const C* from = first;; ++from) {
      if (literal && !full && !(flags & rc::match_continuous))
        while (from != last && unit(*from) != static_cast<wint_t>(prog.code[1].a))
          ++from;
      start = from;
      stack.clear();
      steps = 0;
      for (size_t n = 0; n < 2 * prog.groups + 2; n++)
        caps[n] = nullptr;
      bool found = run(0, from, false);
      if (best_end) {
        for (size_t n = 0; n < best.size(); n++)
          caps[n] = best[n];
        return true;
      }
      if (found)
        return true;
      if (from == last || full || (flags & rc::match_continuous))
        return false;
    }
  }
};

template<class C>
shared_ptr<const __regex_program> compile(const C* first, const C* last, unsigned flags) {
  auto prog = make_shared<__regex_program>();
  prog->flags = flags;
  Parser<C>(*prog, first, last).run();
  return prog;
}

}

namespace __detail {
shared_ptr<const __regex_program> __regex_compile(const char* first, const char* last,
                                                  unsigned flags) {
  return compile(first, last, flags);
}
shared_ptr<const __regex_program> __regex_compile(const wchar_t* first, const wchar_t* last,
                                                  unsigned flags) {
  return compile(first, last, flags);
}
unsigned __regex_groups(const __regex_program& p) noexcept { return p.groups; }
bool __regex_exec(const __regex_program& p, const char* first, const char* last, bool full,
                  unsigned flags, const char** caps) {
  return Machine<char>(p, first, last, full, flags, caps).search();
}
bool __regex_exec(const __regex_program& p, const wchar_t* first, const wchar_t* last,
                  bool full, unsigned flags, const wchar_t** caps) {
  return Machine<wchar_t>(p, first, last, full, flags, caps).search();
}
}

}}
