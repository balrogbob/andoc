// A larger program: an event simulation with mixins, an arena, operators.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
inline void *operator new(size_t, void *p, int) noexcept { return p; }

struct Vec {
  double x = 0, y = 0;
  constexpr Vec() = default;
  constexpr Vec(double x, double y) : x(x), y(y) {}
  constexpr Vec operator+(Vec o) const { return {x + o.x, y + o.y}; }
  constexpr Vec operator-(Vec o) const { return {x - o.x, y - o.y}; }
  constexpr double operator*(Vec o) const { return x * o.x + y * o.y; }
  constexpr Vec operator-() const { return {-x, -y}; }
  Vec &operator+=(Vec o) { return *this = *this + o; }
  friend constexpr Vec operator*(double k, Vec v) { return {k * v.x, k * v.y}; }
};
constexpr Vec operator""_x(long double v) { return {double(v), 0}; }

class Arena {
  struct Block { Block *next; alignas(16) unsigned char mem[1000]; };
  Block *blocks = nullptr;
  size_t used = sizeof Block::mem;
  int allocs = 0;
public:
  Arena() = default;
  Arena(Arena &&) = delete;
  ~Arena() { int n = 0; while (blocks) { Block *b = blocks; blocks = b->next; ::operator delete(b); n++; } printf("arena: %d blocks, %d allocations\n", n, allocs); }
  void *get(size_t n) {
    n = (n + 15) & ~size_t{15};
    if (used + n > sizeof(Block::mem)) {
      Block *b = static_cast<Block *>(::operator new(sizeof(Block)));
      b->next = blocks;
      blocks = b;
      used = 0;
    }
    void *p = blocks->mem + used;
    used += n;
    allocs++;
    return p;
  }
};
void *operator new(size_t n, Arena &a) { return a.get(n); }
void operator delete(void *, Arena &) {}

struct Named { virtual const char *name() const = 0; protected: ~Named() = default; };
class Refs { int refs = 0; public: void ref() { ++refs; } bool unref() { return --refs == 0; } int count() const { return refs; } };

class Body : public virtual Named, public Refs {
protected:
  Vec pos, vel;
  static unsigned next_id;
  const unsigned id = ++next_id;
public:
  Body(Vec p, Vec v) : pos(p), vel{v} {}
  virtual ~Body();
  virtual double mass() const = 0;
  virtual void step(double dt) { pos += dt * vel; }
  virtual Body *clone(Arena &) const = 0;
  double energy() const { return mass() * (vel * vel) / 2; }
  Vec where() const { return pos; }
  unsigned number() const { return id; }
  bool operator<(const Body &o) const { return energy() < o.energy(); }
};
unsigned Body::next_id = 100;
Body::~Body() { printf("~%u ", id); }

struct Spinning { double spin = 1; virtual void turn(double dt) { spin *= 1 - dt; } virtual ~Spinning() {} };

class Ball : public Body {
  double r;
public:
  Ball(Vec p, Vec v, double r) : Body(p, v), r(r) {}
  const char *name() const override { return "ball"; }
  double mass() const override { return r * r * r; }
  Ball *clone(Arena &a) const override { return new (a) Ball(*this); }
};
class Top final : public Spinning, public Body {
public:
  using Body::Body;
  const char *name() const override { return "top"; }
  double mass() const override { return 2; }
  void step(double dt) override { turn(dt); Body::step(spin * dt); }
  void turn(double dt) override { Spinning::turn(dt / 2); }
  Top *clone(Arena &a) const override { return new (a) Top(*this); }
};

class Ref {
  Body *b;
public:
  Ref(Body *b = nullptr) : b(b) { if (b) b->ref(); }
  Ref(const Ref &o) : Ref(o.b) {}
  Ref(Ref &&o) : b(o.b) { o.b = nullptr; }
  Ref &operator=(Ref o) { Body *t = b; b = o.b; o.b = t; return *this; }
  ~Ref() { if (b && b->unref()) b->~Body(); }
  Body *operator->() const { return b; }
  Body &operator*() const { return *b; }
  explicit operator bool() const { return b != nullptr; }
};

struct Event {
  double when;
  enum Type { Step, Report, Kick = 10 } type;
  Ref who;
  union { double amount; int code; };
  Event(double w, Type t, Ref r, double a) : when(w), type(t), who(static_cast<Ref &&>(r)), amount(a) {}
};

class Queue {
  Event **heap = new Event *[64];
  int n = 0;
  static bool before(const Event *a, const Event *b) { return a->when < b->when; }
public:
  ~Queue() { while (n) delete heap[--n]; delete[] heap; }
  void push(Event *e) {
    int i = n++;
    for (; i && before(e, heap[(i - 1) / 2]); i = (i - 1) / 2)
      heap[i] = heap[(i - 1) / 2];
    heap[i] = e;
  }
  Event *pop() {
    if (!n)
      return nullptr;
    Event *top = heap[0], *last = heap[--n];
    int i = 0;
    while (int c = 2 * i + 1) {
      if (c >= n) break;
      if (c + 1 < n && before(heap[c + 1], heap[c])) c++;
      if (!before(heap[c], last)) break;
      heap[i] = heap[c];
      i = c;
    }
    heap[i] = last;
    return top;
  }
  operator bool() const { return n > 0; }
};

int by_energy(const void *a, const void *b) {
  const Ref &x = *static_cast<const Ref *>(a), &y = *static_cast<const Ref *>(b);
  return *x < *y ? -1 : *y < *x;
}

static_assert((Vec(1, 2) + Vec(3, 4)) * Vec(1, 1) == 10, "constexpr operators");

int main() {
  Arena arena;
  {
    Ref bodies[4] = {new (arena) Ball({0, 0}, {1, 2}, 1.5), new (arena) Top(Vec(5, 5), -Vec(1, 1)), new (arena) Ball(2.0_x, {}, 1)};
    bodies[3] = bodies[1]->clone(arena);
    Queue q;
    int k = 0;
    for (Ref &r : bodies) {
      for (int i = 1; i <= 3; ++i)
        q.push(new Event(i * 0.5 + 0.01 * k, Event::Step, r, 0.5));
      q.push(new Event(2 - k * 0.1, Event::Report, r, 0));
      if (!(k++ % 2))
        q.push(new Event(0.75, Event::Kick, r, k));
    }
    while (q) {
      Event *e = q.pop();
      switch (Body &b = *e->who; e->type) {
      case Event::Step: b.step(e->amount); break;
      case Event::Kick: b.step(e->amount * 2); break;
      case Event::Report:
        printf("%4.2f %-5s%u at (%.3f, %.3f) energy %.3f refs %d%s\n", e->when, b.name(), b.number(), b.where().x, b.where().y,
               b.energy(), b.count(), dynamic_cast<Spinning *>(&b) ? " spinning" : "");
      }
      delete e;
    }
    for (int i = 0; i < 4; i++)
      for (int j = i + 1; j < 4; j++)
        if (by_energy(&bodies[i], &bodies[j]) > 0) { Ref t = bodies[i]; bodies[i] = bodies[j]; bodies[j] = t; }
    for (const auto &r : bodies)
      printf("%u:%.2f ", r->number(), r->energy());
    puts("");
  }
  puts("");
}
