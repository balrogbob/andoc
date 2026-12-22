// Bit-fields at the very end of a mapped page: an access must stay inside the
// structure, whatever the field's declared type.
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

struct __attribute__((packed)) A { int f : 3; };
struct __attribute__((packed)) B { unsigned a : 5, b : 6, c : 7; };          // 3 bytes
struct __attribute__((packed)) C { char x; long long v : 37; };              // 6 bytes
union __attribute__((packed)) U { unsigned long long v : 11; char c; };      // 2 bytes
#pragma pack(push, 1)
struct D { unsigned long long lo : 20, hi : 20; };                           // 5 bytes
#pragma pack(pop)

static int fails;
#define CHECK(c) ((c) ? (void)0 : (void)(printf("line %d: %s\n", __LINE__, #c), fails++))

int main(void) {
  long pg = sysconf(_SC_PAGESIZE);
  unsigned char *m = mmap(0, 2 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (m == MAP_FAILED || mprotect(m + pg, pg, PROT_NONE))
    return 1;
  unsigned char *end = m + pg;
  CHECK(sizeof(struct A) == 1 && sizeof(struct B) == 3 && sizeof(struct C) == 6);
  CHECK(sizeof(union U) == 2 && sizeof(struct D) == 5);

  volatile struct A *a = (void *)(end - sizeof *a);
  a->f = -3;
  CHECK(a->f == -3 && (a->f += 2) == -1 && end[-1] == 7);

  memset(end - 16, 0, 16);
  struct B *b = (void *)(end - sizeof *b);
  b->a = 21, b->b = 45, b->c = 99;
  CHECK(b->a == 21 && b->b == 45 && b->c == 99);
  b->b++;
  CHECK(b->a == 21 && b->b == 46 && b->c == 99 && end[-4] == 0);

  memset(end - 16, 0, 16);
  struct C *c = (void *)(end - sizeof *c);
  c->x = 77, c->v = -68000000001;
  CHECK(c->x == 77 && c->v == -68000000001 && end[-7] == 0);

  memset(end - 16, 0, 16);
  union U *u = (void *)(end - sizeof *u);
  u->v = 0x5a5;
  CHECK(u->v == 0x5a5 && u->c == (char)0xa5);

  memset(end - 16, 0, 16);
  struct D *d = (void *)(end - sizeof *d);
  d->lo = 0xabcde, d->hi = 0x12345;
  CHECK(d->lo == 0xabcde && d->hi == 0x12345 && end[-6] == 0);
  if (!fails)
    printf("OK\n");
  return fails != 0;
}
