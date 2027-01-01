/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_string.c - string.h and strings.h. */
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdint.h>
#include <ctype.h>
#include <errno.h>
#include "libc_internal.h"

void *memcpy(void *restrict d, const void *restrict s, size_t n) {
  unsigned char *dp = d;
  const unsigned char *sp = s;
  while (n >= 8) {
    uint64_t v;
    v = *(const volatile uint64_t *)sp;
    *(volatile uint64_t *)dp = v;
    dp += 8;
    sp += 8;
    n -= 8;
  }
  while (n--) *dp++ = *sp++;
  return d;
}

void *memmove(void *d, const void *s, size_t n) {
  unsigned char *dp = d;
  const unsigned char *sp = s;
  if (dp == sp || n == 0) return d;
  if (dp < sp || dp >= sp + n) {
    while (n >= 8) {
      uint64_t v;
      v = *(const volatile uint64_t *)sp;
      *(volatile uint64_t *)dp = v;
      dp += 8;
      sp += 8;
      n -= 8;
    }
    while (n--) *dp++ = *sp++;
  } else {
    dp += n;
    sp += n;
    while (n--) *--dp = *--sp;
  }
  return d;
}

void *mempcpy(void *restrict d, const void *restrict s, size_t n) { return (char *)memcpy(d, s, n) + n; }

void *memset(void *d, int c, size_t n) {
  unsigned char *p = d;
  unsigned char b = (unsigned char)c;
  if (n >= 16) {
    uint64_t v = 0x0101010101010101ull * b;
    while (n >= 8) {
      *(volatile uint64_t *)p = v;
      p += 8;
      n -= 8;
    }
  }
  while (n--) *p++ = b;
  return d;
}

int memcmp(const void *a, const void *b, size_t n) {
  const unsigned char *x = a, *y = b;
  while (n--) {
    if (*x != *y) return *x - *y;
    x++, y++;
  }
  return 0;
}
int bcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
int timingsafe_bcmp(const void *a, const void *b, size_t n) {
  const volatile unsigned char *x = a, *y = b;
  unsigned char r = 0;
  while (n--) r |= *x++ ^ *y++;
  return r != 0;
}
void bcopy(const void *s, void *d, size_t n) { memmove(d, s, n); }
void bzero(void *d, size_t n) { memset(d, 0, n); }
void explicit_bzero(void *d, size_t n) {
  volatile unsigned char *p = d;
  while (n--) *p++ = 0;
}

void *memchr(const void *s, int c, size_t n) {
  const unsigned char *p = s;
  unsigned char ch = (unsigned char)c;
  while (n--) {
    if (*p == ch) return (void *)p;
    p++;
  }
  return NULL;
}
void *memrchr(const void *s, int c, size_t n) {
  const unsigned char *p = (const unsigned char *)s + n;
  unsigned char ch = (unsigned char)c;
  while (n--)
    if (*--p == ch) return (void *)p;
  return NULL;
}
void *rawmemchr(const void *s, int c) {
  const unsigned char *p = s;
  while (*p != (unsigned char)c) p++;
  return (void *)p;
}
void *memccpy(void *restrict d, const void *restrict s, int c, size_t n) {
  unsigned char *dp = d;
  const unsigned char *sp = s;
  unsigned char ch = (unsigned char)c;
  while (n--) {
    if ((*dp++ = *sp++) == ch) return dp;
  }
  return NULL;
}
void *memmem(const void *h, size_t hl, const void *nd, size_t nl) {
  if (nl == 0) return (void *)h;
  if (hl < nl) return NULL;
  const unsigned char *hp = h, *np = nd;
  const unsigned char *last = hp + (hl - nl);
  for (; hp <= last; hp++) {
    hp = memchr(hp, np[0], (size_t)(last - hp) + 1);
    if (!hp) return NULL;
    if (memcmp(hp, np, nl) == 0) return (void *)hp;
  }
  return NULL;
}

size_t strlen(const char *s) {
  const char *p = s;
  while (*p) p++;
  return (size_t)(p - s);
}
size_t strnlen(const char *s, size_t n) {
  size_t i = 0;
  while (i < n && s[i]) i++;
  return i;
}

char *strcpy(char *restrict d, const char *restrict s) {
  char *r = d;
  while ((*d++ = *s++)) {}
  return r;
}
char *stpcpy(char *restrict d, const char *restrict s) {
  while ((*d = *s)) d++, s++;
  return d;
}
char *strncpy(char *restrict d, const char *restrict s, size_t n) {
  size_t i = 0;
  for (; i < n && s[i]; i++) d[i] = s[i];
  for (; i < n; i++) d[i] = 0;
  return d;
}
char *stpncpy(char *restrict d, const char *restrict s, size_t n) {
  size_t i = 0;
  for (; i < n && s[i]; i++) d[i] = s[i];
  char *e = d + i;
  for (; i < n; i++) d[i] = 0;
  return e;
}
size_t strlcpy(char *restrict d, const char *restrict s, size_t n) {
  size_t l = strlen(s);
  if (n) {
    size_t c = l >= n ? n - 1 : l;
    memcpy(d, s, c);
    d[c] = 0;
  }
  return l;
}
size_t strlcat(char *restrict d, const char *restrict s, size_t n) {
  size_t dl = strnlen(d, n);
  size_t sl = strlen(s);
  if (dl == n) return n + sl;
  size_t c = sl >= n - dl ? n - dl - 1 : sl;
  memcpy(d + dl, s, c);
  d[dl + c] = 0;
  return dl + sl;
}
char *strcat(char *restrict d, const char *restrict s) {
  strcpy(d + strlen(d), s);
  return d;
}
char *strncat(char *restrict d, const char *restrict s, size_t n) {
  char *e = d + strlen(d);
  size_t i = 0;
  for (; i < n && s[i]; i++) e[i] = s[i];
  e[i] = 0;
  return d;
}

int strcmp(const char *a, const char *b) {
  while (*a && *a == *b) a++, b++;
  return *(const unsigned char *)a - *(const unsigned char *)b;
}
int strncmp(const char *a, const char *b, size_t n) {
  while (n && *a && *a == *b) a++, b++, n--;
  if (!n) return 0;
  return *(const unsigned char *)a - *(const unsigned char *)b;
}
int strcoll(const char *a, const char *b) { return strcmp(a, b); }
size_t strxfrm(char *restrict d, const char *restrict s, size_t n) {
  size_t l = strlen(s);
  if (n) {
    size_t c = l >= n ? n - 1 : l;
    memcpy(d, s, c);
    d[c] = 0;
  }
  return l;
}

static int lc(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
int strcasecmp(const char *a, const char *b) {
  for (;; a++, b++) {
    int x = lc((unsigned char)*a), y = lc((unsigned char)*b);
    if (x != y || !x) return x - y;
  }
}
int strncasecmp(const char *a, const char *b, size_t n) {
  for (; n; a++, b++, n--) {
    int x = lc((unsigned char)*a), y = lc((unsigned char)*b);
    if (x != y || !x) return x - y;
  }
  return 0;
}

char *strchr(const char *s, int c) {
  char ch = (char)c;
  for (;; s++) {
    if (*s == ch) return (char *)s;
    if (!*s) return NULL;
  }
}
char *strchrnul(const char *s, int c) {
  char ch = (char)c;
  while (*s && *s != ch) s++;
  return (char *)s;
}
char *strrchr(const char *s, int c) {
  char ch = (char)c;
  const char *r = NULL;
  for (;; s++) {
    if (*s == ch) r = s;
    if (!*s) return (char *)r;
  }
}
char *index(const char *s, int c) { return strchr(s, c); }
char *rindex(const char *s, int c) { return strrchr(s, c); }

static void mkset(const char *set, unsigned char *tab) {
  memset(tab, 0, 32);
  for (; *set; set++) tab[(unsigned char)*set >> 3] |= (unsigned char)(1 << ((unsigned char)*set & 7));
}
#define INSET(tab, c) ((tab)[(unsigned char)(c) >> 3] & (1 << ((unsigned char)(c) & 7)))

size_t strspn(const char *s, const char *set) {
  unsigned char t[32];
  mkset(set, t);
  const char *p = s;
  while (*p && INSET(t, *p)) p++;
  return (size_t)(p - s);
}
size_t strcspn(const char *s, const char *set) {
  unsigned char t[32];
  mkset(set, t);
  const char *p = s;
  while (*p && !INSET(t, *p)) p++;
  return (size_t)(p - s);
}
char *strpbrk(const char *s, const char *set) {
  s += strcspn(s, set);
  return *s ? (char *)s : NULL;
}

char *strstr(const char *h, const char *n) {
  size_t nl = strlen(n);
  if (!nl) return (char *)h;
  for (; (h = strchr(h, n[0])); h++)
    if (strncmp(h, n, nl) == 0) return (char *)h;
  return NULL;
}
char *strcasestr(const char *h, const char *n) {
  size_t nl = strlen(n);
  if (!nl) return (char *)h;
  for (; *h; h++)
    if (strncasecmp(h, n, nl) == 0) return (char *)h;
  return NULL;
}

char *strtok_r(char *restrict s, const char *restrict delim, char **restrict save) {
  if (!s) s = *save;
  if (!s) return NULL;
  s += strspn(s, delim);
  if (!*s) {
    *save = NULL;
    return NULL;
  }
  char *e = s + strcspn(s, delim);
  if (*e) {
    *e = 0;
    *save = e + 1;
  } else
    *save = NULL;
  return s;
}
char *strtok(char *restrict s, const char *restrict delim) {
  static char *save;
  return strtok_r(s, delim, &save);
}
char *strsep(char **restrict sp, const char *restrict delim) {
  char *s = *sp;
  if (!s) return NULL;
  char *e = s + strcspn(s, delim);
  if (*e) {
    *e = 0;
    *sp = e + 1;
  } else
    *sp = NULL;
  return s;
}

char *strdup(const char *s) {
  size_t n = strlen(s) + 1;
  char *p = malloc(n);
  return p ? memcpy(p, s, n) : NULL;
}
char *strndup(const char *s, size_t n) {
  size_t l = strnlen(s, n);
  char *p = malloc(l + 1);
  if (!p) return NULL;
  memcpy(p, s, l);
  p[l] = 0;
  return p;
}

int ffs(int i) { return i ? __builtin_ctz((unsigned)i) + 1 : 0; }
int ffsl(long i) { return i ? __builtin_ctzl((unsigned long)i) + 1 : 0; }
int ffsll(long long i) { return i ? __builtin_ctzll((unsigned long long)i) + 1 : 0; }

/* strverscmp: digit runs compare numerically; leading zeros make a run
 * "fractional". Same state machine and result table as the GNU function. */
int strverscmp(const char *s1, const char *s2) {
  static const unsigned char next_state[12] = {0, 3, 9, 0, 3, 3, 0, 6, 6, 0, 6, 9};
  /* rows: S_N S_I S_F S_Z; columns: x/x x/d x/0 d/x d/d d/0 0/x 0/d 0/0 ; 2 = CMP, 3 = LEN */
  static const signed char result_type[36] = {
    2, 2, 2, 2, 3, 2, 2, 2, 2,
    2, -1, -1, 1, 3, 3, 1, 3, 3,
    2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 1, 1, -1, 2, 2, -1, 2, 2};
  const unsigned char *p1 = (const unsigned char *)s1, *p2 = (const unsigned char *)s2;
  if (p1 == p2) return 0;
  unsigned char c1 = *p1++, c2 = *p2++;
  int state = (c1 == '0') + (isdigit(c1) != 0);
  int diff;
  while ((diff = c1 - c2) == 0) {
    if (c1 == 0) return diff;
    state = next_state[state];
    c1 = *p1++;
    c2 = *p2++;
    state += (c1 == '0') + (isdigit(c1) != 0);
  }
  int r = result_type[state * 3 + ((c2 == '0') + (isdigit(c2) != 0))];
  if (r == 2) return diff;
  if (r == 3) {
    while (isdigit(*p1++))
      if (!isdigit(*p2++)) return 1;
    return isdigit(*p2) ? -1 : diff;
  }
  return r;
}
