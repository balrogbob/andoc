// A small expression interpreter: class-heavy code.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

namespace ast {
class Visitor;
class Node {
  static int live_;
public:
  Node() { live_++; }
  Node(const Node &) = delete;
  Node &operator=(const Node &) = delete;
  virtual ~Node() { live_--; }
  virtual void accept(Visitor &v) const = 0;
  static int live() { return live_; }
};
int Node::live_ = 0;

class Owner {
  Node *p_;
public:
  explicit Owner(Node *p = nullptr) : p_(p) {}
  Owner(Owner &&o) noexcept : p_(o.p_) { o.p_ = nullptr; }
  Owner &operator=(Owner &&o) noexcept { delete p_; p_ = o.p_; o.p_ = nullptr; return *this; }
  ~Owner() { delete p_; }
  Node *operator->() const { return p_; }
  Node &operator*() const { return *p_; }
  explicit operator bool() const { return p_ != nullptr; }
};

class Number : public Node {
public:
  const double value;
  explicit Number(double v) : value(v) {}
  void accept(Visitor &v) const override;
};
class Variable : public Node {
public:
  char name[8];
  explicit Variable(const char *s, int n) { memcpy(name, s, n); name[n] = 0; }
  void accept(Visitor &v) const override;
};
class Binary : public Node {
public:
  char op;
  Owner lhs, rhs;
  Binary(char op, Owner l, Owner r) : op(op), lhs(static_cast<Owner &&>(l)), rhs(static_cast<Owner &&>(r)) {}
  void accept(Visitor &v) const override;
};
class Visitor {
public:
  virtual void visit(const Number &) = 0;
  virtual void visit(const Variable &) = 0;
  virtual void visit(const Binary &) = 0;
protected:
  ~Visitor() {}
};
void Number::accept(Visitor &v) const { v.visit(*this); }
void Variable::accept(Visitor &v) const { v.visit(*this); }
void Binary::accept(Visitor &v) const { v.visit(*this); }
}

class Table {
  struct Entry { char name[8]; double value; Entry *next; };
  Entry *buckets[16] = {};
  static unsigned hash(const char *s) { unsigned h = 5381; while (*s) h = h * 33 + *s++; return h % 16; }
public:
  Table() = default;
  ~Table() { for (Entry *&b : buckets) while (b) { Entry *n = b->next; delete b; b = n; } }
  double &operator[](const char *name) {
    unsigned h = hash(name);
    for (Entry *e = buckets[h]; e; e = e->next)
      if (!strcmp(e->name, name))
        return e->value;
    Entry *e = new Entry();
    strcpy(e->name, name);
    e->next = buckets[h];
    buckets[h] = e;
    return e->value;
  }
};

class Eval final : public ast::Visitor {
  Table &vars;
  double result = 0;
public:
  Eval(Table &t) : vars(t) {}
  double operator()(const ast::Node &n) { n.accept(*this); return result; }
  void visit(const ast::Number &n) override { result = n.value; }
  void visit(const ast::Variable &n) override { result = vars[n.name]; }
  void visit(const ast::Binary &n) override {
    double a = (*this)(*n.lhs), b = (*this)(*n.rhs);
    switch (n.op) {
    case '+': result = a + b; break;
    case '-': result = a - b; break;
    case '*': result = a * b; break;
    case '/': result = b ? a / b : 0; break;
    }
  }
};
class Print final : public ast::Visitor {
public:
  void visit(const ast::Number &n) override { printf("%g", n.value); }
  void visit(const ast::Variable &n) override { printf("%s", n.name); }
  void visit(const ast::Binary &n) override { putchar('('); n.lhs->accept(*this); printf(" %c ", n.op); n.rhs->accept(*this); putchar(')'); }
};

class Parser {
  const char *p;
  void skip() { while (isspace(*p)) ++p; }
  ast::Owner primary() {
    skip();
    if (*p == '(') { ++p; auto e = sum(); skip(); ++p; return e; }
    if (isalpha(*p)) { const char *s = p; while (isalnum(*p)) ++p; return ast::Owner(new ast::Variable(s, int(p - s))); }
    char *end;
    double v = strtod(p, &end);
    p = end;
    return ast::Owner{new ast::Number(v)};
  }
  ast::Owner level(ast::Owner (Parser::*next)(), const char *ops) {
    ast::Owner l = (this->*next)();
    for (;;) {
      skip();
      if (!*p || !strchr(ops, *p)) return l;
      char op = *p++;
      ast::Owner r = (this->*next)();
      l = ast::Owner(new ast::Binary(op, static_cast<ast::Owner &&>(l), static_cast<ast::Owner &&>(r)));
    }
  }
  ast::Owner product() { return level(&Parser::primary, "*/"); }
public:
  explicit Parser(const char *s) : p(s) {}
  ast::Owner sum() { return level(&Parser::product, "+-"); }
};

int main() {
  Table t;
  t["x"] = 3;
  t["pi"] = 3.25;
  const char *src[] = {"1 + 2 * 3", "(1 + 2) * x - 4 / 8", "pi * x * x", "y + 1", "((((7))))"};
  for (auto s : src) {
    ast::Owner e = Parser(s).sum();
    if (!e) continue;
    Print pr;
    e->accept(pr);
    printf(" = %g (%d nodes)\n", Eval(t)(*e), ast::Node::live());
  }
  printf("%d live\n", ast::Node::live());
}
