/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_ctype.c - character classification. The narrow functions are ASCII-only
 * (the C and UTF-8 locales); the wide ones know the common Unicode scripts
 * (Latin, Greek, Cyrillic, ... letters, simple case mapping, East Asian width). */
#include <ctype.h>
#include <wctype.h>
#include <wchar.h>
#include <string.h>
#include "libc_internal.h"

#undef isalnum
#undef isalpha
#undef isblank
#undef iscntrl
#undef isdigit
#undef isgraph
#undef islower
#undef isprint
#undef ispunct
#undef isspace
#undef isupper
#undef isxdigit
#undef tolower
#undef toupper
#undef isascii
#undef toascii
#undef _tolower
#undef _toupper

int isdigit(int c) { return c >= '0' && c <= '9'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int isalpha(int c) { return islower(c) || isupper(c); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int isblank(int c) { return c == ' ' || c == '\t'; }
int iscntrl(int c) { return (c >= 0 && c < 32) || c == 127; }
int isgraph(int c) { return c > 32 && c < 127; }
int isprint(int c) { return c >= 32 && c < 127; }
int ispunct(int c) { return isgraph(c) && !isalnum(c); }
int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
int isascii(int c) { return (c & ~0x7f) == 0; }
int toascii(int c) { return c & 0x7f; }
int tolower(int c) { return isupper(c) ? c + 32 : c; }
int toupper(int c) { return islower(c) ? c - 32 : c; }
int _tolower(int c) { return c | 0x20; }
int _toupper(int c) { return c & 0x5f; }

#define L1(name) int name##_l(int c, locale_t l) { (void)l; return name(c); }
L1(isalnum) L1(isalpha) L1(isblank) L1(iscntrl) L1(isdigit) L1(isgraph) L1(islower)
L1(isprint) L1(ispunct) L1(isspace) L1(isupper) L1(isxdigit) L1(tolower) L1(toupper)

/* ---- wide ---- */
typedef struct { unsigned lo, hi; } range;

static int in_ranges(const range *r, size_t n, unsigned c) {
  size_t lo = 0, hi = n;
  while (lo < hi) {
    size_t m = (lo + hi) / 2;
    if (c < r[m].lo) hi = m;
    else if (c > r[m].hi) lo = m + 1;
    else return 1;
  }
  return 0;
}

static const range alpha_r[] = {
  {0x41, 0x5a}, {0x61, 0x7a}, {0xaa, 0xaa}, {0xb5, 0xb5}, {0xba, 0xba}, {0xc0, 0xd6},
  {0xd8, 0xf6}, {0xf8, 0x2c1}, {0x2c6, 0x2d1}, {0x2e0, 0x2e4}, {0x370, 0x374}, {0x376, 0x377},
  {0x37a, 0x37d}, {0x37f, 0x37f}, {0x386, 0x386}, {0x388, 0x3f5}, {0x3f7, 0x481}, {0x48a, 0x52f},
  {0x531, 0x556}, {0x561, 0x587}, {0x5d0, 0x5ea}, {0x620, 0x64a}, {0x671, 0x6d3}, {0x904, 0x939},
  {0xe01, 0xe30}, {0x10a0, 0x10ff}, {0x1100, 0x11ff}, {0x1e00, 0x1fff}, {0x2c00, 0x2dff},
  {0x3041, 0x3096}, {0x30a1, 0x30fa}, {0x3400, 0x4dbf}, {0x4e00, 0x9fff}, {0xa000, 0xa48c},
  {0xac00, 0xd7a3}, {0xf900, 0xfaff}, {0xff21, 0xff3a}, {0xff41, 0xff5a}, {0xff66, 0xffdc},
  {0x10000, 0x100fa}, {0x20000, 0x2fa1f},
};
static const range digit_r[] = {{0x30, 0x39}};
static const range space_r[] = {
  {0x9, 0xd}, {0x20, 0x20}, {0x1680, 0x1680}, {0x2000, 0x2006}, {0x2008, 0x200a},
  {0x2028, 0x2029}, {0x205f, 0x205f}, {0x3000, 0x3000},
};
static const range cntrl_r[] = {{0, 0x1f}, {0x7f, 0x9f}, {0x2028, 0x2029}};
static const range nonprint_r[] = {
  {0, 0x1f}, {0x7f, 0x9f}, {0x2028, 0x2029}, {0xd800, 0xdfff}, {0xfdd0, 0xfdef}, {0xfffe, 0xffff},
  {0x110000, 0xffffffffu},
};
static const range zero_r[] = {
  {0x300, 0x36f}, {0x483, 0x489}, {0x591, 0x5bd}, {0x610, 0x61a}, {0x64b, 0x65f}, {0x200b, 0x200f},
  {0x202a, 0x202e}, {0x2060, 0x2064}, {0x20d0, 0x20f0}, {0xfe00, 0xfe0f}, {0xfe20, 0xfe2f},
  {0xfeff, 0xfeff}, {0xe0100, 0xe01ef},
};
static const range wide_r[] = {
  {0x1100, 0x115f}, {0x231a, 0x231b}, {0x2329, 0x232a}, {0x23e9, 0x23ec}, {0x25fd, 0x25fe},
  {0x2614, 0x2615}, {0x2648, 0x2653}, {0x267f, 0x267f}, {0x2693, 0x2693}, {0x26a1, 0x26a1},
  {0x26aa, 0x26ab}, {0x26bd, 0x26be}, {0x26c4, 0x26c5}, {0x26ce, 0x26ce}, {0x26d4, 0x26d4},
  {0x26ea, 0x26ea}, {0x26f2, 0x26f3}, {0x26f5, 0x26f5}, {0x26fa, 0x26fa}, {0x26fd, 0x26fd},
  {0x2705, 0x2705}, {0x270a, 0x270b}, {0x2728, 0x2728}, {0x274c, 0x274c}, {0x274e, 0x274e},
  {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797}, {0x27b0, 0x27b0}, {0x27bf, 0x27bf},
  {0x2b1b, 0x2b1c}, {0x2b50, 0x2b50}, {0x2b55, 0x2b55}, {0x2e80, 0x303e}, {0x3041, 0x33ff},
  {0x3400, 0x4dbf}, {0x4e00, 0xa4cf}, {0xa960, 0xa97f}, {0xac00, 0xd7a3}, {0xf900, 0xfaff},
  {0xfe30, 0xfe6f}, {0xff00, 0xff60}, {0xffe0, 0xffe6}, {0x1f300, 0x1f64f}, {0x1f680, 0x1f6ff},
  {0x1f900, 0x1f9ff}, {0x20000, 0x2fffd}, {0x30000, 0x3fffd},
};
#define IN(t, c) in_ranges(t, PX_ARRAY_LEN(t), (unsigned)(c))

static int w_isupper(unsigned c);
static int w_islower(unsigned c);

int iswalpha(wint_t c) { return IN(alpha_r, c); }
int iswdigit(wint_t c) { return c >= '0' && c <= '9'; }
int iswalnum(wint_t c) { return iswalpha(c) || iswdigit(c); }
int iswspace(wint_t c) { return IN(space_r, c); }
int iswblank(wint_t c) { return c == ' ' || c == '\t' || c == 0x1680 || (c >= 0x2000 && c <= 0x2006) || (c >= 0x2008 && c <= 0x200a) || c == 0x205f || c == 0x3000; }
int iswcntrl(wint_t c) { return IN(cntrl_r, c); }
int iswprint(wint_t c) { return !IN(nonprint_r, c); }
int iswgraph(wint_t c) { return iswprint(c) && !iswspace(c); }
int iswpunct(wint_t c) { return iswgraph(c) && !iswalnum(c); }
int iswxdigit(wint_t c) { return isxdigit((int)c) && c < 128; }
int iswupper(wint_t c) { return w_isupper(c); }
int iswlower(wint_t c) { return w_islower(c); }

wint_t towlower(wint_t c) {
  if (c < 128) return (c >= 'A' && c <= 'Z') ? c + 32 : c;
  if ((c >= 0xc0 && c <= 0xde && c != 0xd7)) return c + 32;
  if (c >= 0x100 && c <= 0x17f) {
    if (c == 0x130) return 'i';
    if (c == 0x178) return 0xff;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e)) return (c & 1) ? c + 1 : c;
    if (c == 0x138 || c == 0x149 || c == 0x17f) return c;
    return (c & 1) ? c : c + 1;
  }
  if (c >= 0x391 && c <= 0x3a9 && c != 0x3a2) return c + 32;
  if (c == 0x386) return 0x3ac;
  if (c >= 0x388 && c <= 0x38a) return c + 37;
  if (c >= 0x410 && c <= 0x42f) return c + 32;
  if (c >= 0x400 && c <= 0x40f) return c + 80;
  if (c >= 0x460 && c <= 0x481) return (c & 1) ? c : c + 1;
  if (c >= 0x48a && c <= 0x4bf) return (c & 1) ? c : c + 1;
  if (c >= 0x531 && c <= 0x556) return c + 48;
  if (c >= 0x1e00 && c <= 0x1eff && !(c >= 0x1e96 && c <= 0x1e9f)) return (c & 1) ? c : c + 1;
  if (c >= 0xff21 && c <= 0xff3a) return c + 32;
  return c;
}

wint_t towupper(wint_t c) {
  if (c < 128) return (c >= 'a' && c <= 'z') ? c - 32 : c;
  if (c == 0xb5) return 0x39c;
  if ((c >= 0xe0 && c <= 0xfe && c != 0xf7)) return c - 32;
  if (c == 0xff) return 0x178;
  if (c >= 0x100 && c <= 0x17f) {
    if (c == 0x131) return 'I';
    if (c == 0x17f) return 'S';
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e)) return (c & 1) ? c : c - 1;
    if (c == 0x138 || c == 0x149 || c == 0x178) return c;
    return (c & 1) ? c - 1 : c;
  }
  if (c >= 0x3b1 && c <= 0x3c9 && c != 0x3c2) return c - 32;
  if (c == 0x3c2) return 0x3a3;
  if (c == 0x3ac) return 0x386;
  if (c >= 0x3ad && c <= 0x3af) return c - 37;
  if (c >= 0x430 && c <= 0x44f) return c - 32;
  if (c >= 0x450 && c <= 0x45f) return c - 80;
  if (c >= 0x460 && c <= 0x481) return (c & 1) ? c - 1 : c;
  if (c >= 0x48a && c <= 0x4bf) return (c & 1) ? c - 1 : c;
  if (c >= 0x561 && c <= 0x586) return c - 48;
  if (c >= 0x1e00 && c <= 0x1eff && !(c >= 0x1e96 && c <= 0x1e9f)) return (c & 1) ? c - 1 : c;
  if (c >= 0xff41 && c <= 0xff5a) return c - 32;
  return c;
}

static int w_isupper(unsigned c) { return iswalpha(c) && towlower(c) != c; }
static int w_islower(unsigned c) {
  if (c == 0xdf || c == 0x138 || c == 0x149 || c == 0xaa || c == 0xba) return 1;
  return iswalpha(c) && towupper(c) != c;
}

/* wctype names */
static const char *const wct_names[] = {"alnum", "alpha", "blank", "cntrl", "digit", "graph",
                                        "lower", "print", "punct", "space", "upper", "xdigit"};
wctype_t wctype(const char *name) {
  for (size_t i = 0; i < PX_ARRAY_LEN(wct_names); i++)
    if (strcmp(name, wct_names[i]) == 0) return i + 1;
  return 0;
}
int iswctype(wint_t c, wctype_t t) {
  switch (t) {
    case 1: return iswalnum(c);
    case 2: return iswalpha(c);
    case 3: return iswblank(c);
    case 4: return iswcntrl(c);
    case 5: return iswdigit(c);
    case 6: return iswgraph(c);
    case 7: return iswlower(c);
    case 8: return iswprint(c);
    case 9: return iswpunct(c);
    case 10: return iswspace(c);
    case 11: return iswupper(c);
    case 12: return iswxdigit(c);
  }
  return 0;
}
static const int trans_lower = 1, trans_upper = 2;
wctrans_t wctrans(const char *name) {
  if (strcmp(name, "tolower") == 0) return &trans_lower;
  if (strcmp(name, "toupper") == 0) return &trans_upper;
  return 0;
}
wint_t towctrans(wint_t c, wctrans_t t) {
  if (t == &trans_lower) return towlower(c);
  if (t == &trans_upper) return towupper(c);
  return c;
}
#define W1(name) int name##_l(wint_t c, locale_t l) { (void)l; return name(c); }
W1(iswalnum) W1(iswalpha) W1(iswdigit) W1(iswspace) W1(iswupper) W1(iswlower) W1(iswprint) W1(iswpunct)
wint_t towlower_l(wint_t c, locale_t l) { (void)l; return towlower(c); }
wint_t towupper_l(wint_t c, locale_t l) { (void)l; return towupper(c); }

int wcwidth(wchar_t wc) {
  unsigned c = (unsigned)wc;
  if (c == 0) return 0;
  if (c < 32 || (c >= 0x7f && c < 0xa0)) return -1;
  if (c < 0x300) return 1;
  if (IN(zero_r, c)) return 0;
  if (IN(nonprint_r, c)) return -1;
  if (IN(wide_r, c)) return 2;
  return 1;
}
int wcswidth(const wchar_t *s, size_t n) {
  int w = 0;
  for (; n && *s; n--, s++) {
    int k = wcwidth(*s);
    if (k < 0) return -1;
    w += k;
  }
  return w;
}
