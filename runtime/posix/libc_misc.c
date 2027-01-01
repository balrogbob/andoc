/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_misc.c - getopt, libgen, fnmatch, err. */
#define _GNU_SOURCE 1
#include <string.h>
#include <getopt.h>
#include <libgen.h>
#include <fnmatch.h>
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <ctype.h>
#include <wctype.h>
#include "libc_internal.h"
#undef basename

/* ---- getopt ---- */

char *optarg;
int optind = 1, opterr = 1, optopt = '?';

static char *nextchar;
static int first_nonopt, last_nonopt;
static int ordering; /* 0 permute, 1 require order, 2 return in order */
static int initialized;

static void exchange(char **argv) {
  int bottom = first_nonopt, middle = last_nonopt, top = optind;
  while (top > middle && middle > bottom) {
    if (top - middle > middle - bottom) {
      int len = middle - bottom;
      for (int i = 0; i < len; i++) {
        char *t = argv[bottom + i];
        argv[bottom + i] = argv[top - (middle - bottom) + i];
        argv[top - (middle - bottom) + i] = t;
      }
      top -= len;
    } else {
      int len = top - middle;
      for (int i = 0; i < len; i++) {
        char *t = argv[bottom + i];
        argv[bottom + i] = argv[middle + i];
        argv[middle + i] = t;
      }
      bottom += len;
    }
  }
  first_nonopt += optind - last_nonopt;
  last_nonopt = optind;
}

#define NONOPT(a) ((a)[0] != '-' || (a)[1] == '\0')

static void gerr(const char *optstring, const char *fmt, ...) {
  if (!opterr || optstring[0] == ':') return;
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
}

static int getopt_core(int argc, char *const *argvc, const char *optstring, const struct option *longopts,
                       int *longind, int long_only) {
  char **argv = (char **)argvc;
  optarg = NULL;
  if (optind == 0 || !initialized) {
    if (optind == 0) optind = 1;
    first_nonopt = last_nonopt = optind;
    nextchar = NULL;
    ordering = 0;
    if (optstring[0] == '-') ordering = 2;
    else if (optstring[0] == '+') ordering = 1;
    else if (getenv("POSIXLY_CORRECT")) ordering = 1;
    initialized = 1;
  }
  const char *os = optstring;
  if (*os == '-' || *os == '+') os++;
  int colon = optstring[0] == ':' || ((optstring[0] == '-' || optstring[0] == '+') && optstring[1] == ':');
  const char *prog = argv[0];

  if (!nextchar || !*nextchar) {
    if (last_nonopt > optind) last_nonopt = optind;
    if (first_nonopt > optind) first_nonopt = optind;
    if (ordering == 0) {
      if (first_nonopt != last_nonopt && last_nonopt != optind) exchange(argv);
      else if (last_nonopt != optind) first_nonopt = optind;
      while (optind < argc && NONOPT(argv[optind])) optind++;
      last_nonopt = optind;
    }
    if (optind != argc && strcmp(argv[optind], "--") == 0) {
      optind++;
      if (first_nonopt != last_nonopt && last_nonopt != optind) exchange(argv);
      else if (first_nonopt == last_nonopt) first_nonopt = optind;
      last_nonopt = argc;
      optind = argc;
    }
    if (optind == argc) {
      if (first_nonopt != last_nonopt) optind = first_nonopt;
      return -1;
    }
    if (NONOPT(argv[optind])) {
      if (ordering == 1) return -1;
      optarg = argv[optind++];
      return 1;
    }
    nextchar = argv[optind] + 1 + (longopts != NULL && argv[optind][1] == '-');
  }

  if (longopts && (argv[optind][1] == '-' || (long_only && (argv[optind][2] || !strchr(os, argv[optind][1]))))) {
    const char *nameend;
    const struct option *pfound = NULL;
    int exact = 0, ambig = 0, indfound = -1;
    for (nameend = nextchar; *nameend && *nameend != '='; nameend++) {}
    size_t namelen = (size_t)(nameend - nextchar);
    int i = 0;
    for (const struct option *p = longopts; p->name; p++, i++) {
      if (strncmp(p->name, nextchar, namelen) == 0) {
        if (namelen == strlen(p->name)) {
          pfound = p;
          indfound = i;
          exact = 1;
          break;
        } else if (!pfound) {
          pfound = p;
          indfound = i;
        } else if (long_only || pfound->has_arg != p->has_arg || pfound->flag != p->flag || pfound->val != p->val)
          ambig = 1;
      }
    }
    if (ambig && !exact) {
      if (opterr && !colon) {
        fprintf(stderr, "%s: option '%s%s' is ambiguous; possibilities:", prog,
                argv[optind][1] == '-' ? "--" : "-", nextchar);
        for (const struct option *p = longopts; p->name; p++)
          if (strncmp(p->name, nextchar, namelen) == 0) fprintf(stderr, " '%s%s'", argv[optind][1] == '-' ? "--" : "-", p->name);
        fputc('\n', stderr);
      }
      nextchar += strlen(nextchar);
      optind++;
      optopt = 0;
      return '?';
    }
    if (pfound) {
      optind++;
      if (*nameend) {
        if (pfound->has_arg) optarg = (char *)nameend + 1;
        else {
          if (opterr && !colon) {
            if (argv[optind - 1][1] == '-')
              fprintf(stderr, "%s: option '--%s' doesn't allow an argument\n", prog, pfound->name);
            else
              fprintf(stderr, "%s: option '%c%s' doesn't allow an argument\n", prog, argv[optind - 1][0], pfound->name);
          }
          nextchar += strlen(nextchar);
          optopt = pfound->val;
          return '?';
        }
      } else if (pfound->has_arg == 1) {
        if (optind < argc) optarg = argv[optind++];
        else {
          if (opterr && !colon)
            fprintf(stderr, "%s: option '%s%s' requires an argument\n", prog,
                    argv[optind - 1][1] == '-' ? "--" : "-", pfound->name);
          nextchar += strlen(nextchar);
          optopt = pfound->val;
          return colon ? ':' : '?';
        }
      }
      nextchar += strlen(nextchar);
      if (longind) *longind = indfound;
      if (pfound->flag) {
        *pfound->flag = pfound->val;
        return 0;
      }
      return pfound->val;
    }
    if (!long_only || argv[optind][1] == '-' || !strchr(os, *nextchar)) {
      if (opterr && !colon)
        fprintf(stderr, "%s: unrecognized option '%s%s'\n", prog, argv[optind][1] == '-' ? "--" : "-", nextchar);
      nextchar = (char *)"";
      optind++;
      optopt = 0;
      return '?';
    }
  }

  char c = *nextchar++;
  const char *temp = strchr(os, c);
  if (!*nextchar) ++optind;
  if (!temp || c == ':' || c == ';') {
    if (opterr && !colon) fprintf(stderr, "%s: invalid option -- '%c'\n", prog, c);
    optopt = (unsigned char)c;
    return '?';
  }
  if (temp[1] == ':') {
    if (temp[2] == ':') {
      if (*nextchar) {
        optarg = nextchar;
        optind++;
      } else
        optarg = NULL;
      nextchar = NULL;
    } else {
      if (*nextchar) {
        optarg = nextchar;
        optind++;
      } else if (optind == argc) {
        if (opterr && !colon) fprintf(stderr, "%s: option requires an argument -- '%c'\n", prog, c);
        optopt = (unsigned char)c;
        c = colon ? ':' : '?';
      } else
        optarg = argv[optind++];
      nextchar = NULL;
    }
  }
  return (unsigned char)c;
}

int getopt(int argc, char *const *argv, const char *optstring) {
  return getopt_core(argc, argv, optstring, NULL, NULL, 0);
}
int getopt_long(int argc, char *const *argv, const char *optstring, const struct option *lo, int *li) {
  return getopt_core(argc, argv, optstring, lo, li, 0);
}
int getopt_long_only(int argc, char *const *argv, const char *optstring, const struct option *lo, int *li) {
  return getopt_core(argc, argv, optstring, lo, li, 1);
}

/* ---- libgen ---- */

char *dirname(char *path) {
  static char dot[] = ".";
  char *last_slash = path ? strrchr(path, '/') : NULL;
  if (last_slash && last_slash != path && last_slash[1] == '\0') {
    char *runp = last_slash;
    while (runp != path && runp[-1] == '/') --runp;
    if (runp != path) last_slash = memrchr(path, '/', (size_t)(runp - path));
  }
  if (last_slash) {
    char *runp = last_slash;
    while (runp != path && runp[-1] == '/') --runp;
    if (runp == path) {
      if (last_slash == path + 1) ++last_slash;
      else last_slash = path + 1;
    } else
      last_slash = runp;
    last_slash[0] = 0;
  } else
    path = dot;
  return path;
}

char *__xpg_basename(char *path) {
  static char dot[] = ".";
  static char slash[] = "/";
  if (!path || !*path) return dot;
  char *end = path + strlen(path);
  while (end > path + 1 && end[-1] == '/') end--;
  if (end == path + 1 && path[0] == '/') {
    return slash;
  }
  *end = 0;
  char *p = strrchr(path, '/');
  return p ? p + 1 : path;
}

char *basename(const char *path) {
  const char *p = strrchr(path, '/');
  return (char *)(p ? p + 1 : path);
}

/* ---- fnmatch ---- */

static unsigned fn_next(const char **s) {
  unsigned cp;
  int l = __lc_utf8_decode(*s, 4, &cp);
  if (l <= 0) {
    cp = (unsigned char)**s;
    l = 1;
  }
  *s += l;
  return cp;
}
static unsigned fn_fold(unsigned c, int flags) { return (flags & FNM_CASEFOLD) ? (unsigned)towlower((wint_t)c) : c; }

static int class_match(const char *name, size_t n, unsigned c) {
  struct { const char *nm; int (*fn)(wint_t); } t[] = {
    {"alpha", iswalpha}, {"digit", iswdigit}, {"alnum", iswalnum}, {"upper", iswupper},
    {"lower", iswlower}, {"space", iswspace}, {"blank", iswblank}, {"punct", iswpunct},
    {"print", iswprint}, {"graph", iswgraph}, {"cntrl", iswcntrl}, {"xdigit", iswxdigit},
  };
  for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
    if (strlen(t[i].nm) == n && strncmp(t[i].nm, name, n) == 0) return t[i].fn((wint_t)c);
  return 0;
}

/* returns 1 matched, 0 not matched, -1 bad bracket (treat '[' literally) */
static int bracket(const char **pp, unsigned c, int flags) {
  const char *p = *pp; /* after '[' */
  int neg = 0, ok = 0;
  if (*p == '!' || *p == '^') {
    neg = 1;
    p++;
  }
  const char *start = p;
  unsigned cf = fn_fold(c, flags);
  for (;;) {
    if (!*p) return -1;
    if (*p == ']' && p != start) {
      p++;
      break;
    }
    if (*p == '[' && p[1] == ':') {
      const char *e = strstr(p + 2, ":]");
      if (e) {
        if (class_match(p + 2, (size_t)(e - p - 2), c)) ok = 1;
        else if ((flags & FNM_CASEFOLD) && class_match(p + 2, (size_t)(e - p - 2), cf)) ok = 1;
        p = e + 2;
        continue;
      }
    }
    unsigned lo;
    if (*p == '\\' && !(flags & FNM_NOESCAPE) && p[1]) {
      p++;
    }
    lo = fn_next(&p);
    unsigned hi = lo;
    if (*p == '-' && p[1] && p[1] != ']') {
      p++;
      if (*p == '\\' && !(flags & FNM_NOESCAPE) && p[1]) p++;
      hi = fn_next(&p);
    }
    if ((cf >= fn_fold(lo, flags) && cf <= fn_fold(hi, flags)) || (c >= lo && c <= hi)) ok = 1;
  }
  *pp = p;
  return ok != neg;
}

static int fn_match(const char *pat, const char *s, int flags, const char *sstart) {
  for (;;) {
    char pc = *pat;
    if (pc == 0) {
      if (!*s) return 0;
      if ((flags & FNM_LEADING_DIR) && *s == '/') return 0;
      return FNM_NOMATCH;
    }
    if (pc == '?') {
      if (!*s) return FNM_NOMATCH;
      if ((flags & FNM_PATHNAME) && *s == '/') return FNM_NOMATCH;
      if ((flags & FNM_PERIOD) && *s == '.' && (s == sstart || ((flags & FNM_PATHNAME) && s[-1] == '/')))
        return FNM_NOMATCH;
      fn_next(&s);
      pat++;
      continue;
    }
    if (pc == '*') {
      while (*pat == '*') pat++;
      if ((flags & FNM_PERIOD) && *s == '.' && (s == sstart || ((flags & FNM_PATHNAME) && s[-1] == '/')))
        return FNM_NOMATCH;
      if (!*pat) {
        if (flags & FNM_PATHNAME) return strchr(s, '/') ? ((flags & FNM_LEADING_DIR) ? 0 : FNM_NOMATCH) : 0;
        return 0;
      }
      for (const char *t = s;; ) {
        if (fn_match(pat, t, flags, sstart) == 0) return 0;
        if (!*t) break;
        if ((flags & FNM_PATHNAME) && *t == '/') break;
        fn_next(&t);
      }
      return FNM_NOMATCH;
    }
    if (pc == '[') {
      if (!*s) return FNM_NOMATCH;
      if ((flags & FNM_PATHNAME) && *s == '/') return FNM_NOMATCH;
      if ((flags & FNM_PERIOD) && *s == '.' && (s == sstart || ((flags & FNM_PATHNAME) && s[-1] == '/')))
        return FNM_NOMATCH;
      const char *p = pat + 1;
      unsigned c = fn_next(&s);
      int r = bracket(&p, c, flags);
      if (r < 0) {
        /* no closing bracket: '[' is an ordinary character */
        if (c != '[') return FNM_NOMATCH;
        pat++;
        continue;
      }
      if (!r) return FNM_NOMATCH;
      pat = p;
      continue;
    }
    if (pc == '\\' && !(flags & FNM_NOESCAPE)) {
      pat++;
      if (!*pat) return FNM_NOMATCH;
    }
    if (*pat == '/' && (flags & FNM_PATHNAME) && *s == '/') {
      pat++;
      s++;
      continue;
    }
    unsigned pcp = fn_next(&pat);
    if (!*s) return FNM_NOMATCH;
    unsigned sc = fn_next(&s);
    if (fn_fold(pcp, flags) != fn_fold(sc, flags)) return FNM_NOMATCH;
  }
}

int fnmatch(const char *pat, const char *s, int flags) {
  if ((flags & FNM_LEADING_DIR)) {
    /* a match of a leading directory part suffices */
    return fn_match(pat, s, flags, s);
  }
  return fn_match(pat, s, flags, s);
}

/* ---- err.h ---- */

static const char *prog(void) {
  if (program_invocation_short_name && program_invocation_short_name[0]) return program_invocation_short_name;
  return "a.out";
}
static void vwarn_common(int with_errno, const char *fmt, va_list ap) {
  int e = errno;
  fflush(stdout);
  fprintf(stderr, "%s: ", prog());
  if (fmt) {
    vfprintf(stderr, fmt, ap);
    if (with_errno) fputs(": ", stderr);
  }
  if (with_errno) fputs(strerror(e), stderr);
  fputc('\n', stderr);
}
void vwarn(const char *fmt, va_list ap) { vwarn_common(1, fmt, ap); }
void vwarnx(const char *fmt, va_list ap) { vwarn_common(0, fmt, ap); }
void warn(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vwarn_common(1, fmt, ap);
  va_end(ap);
}
void warnx(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vwarn_common(0, fmt, ap);
  va_end(ap);
}
void verr(int status, const char *fmt, va_list ap) {
  vwarn_common(1, fmt, ap);
  exit(status);
}
void verrx(int status, const char *fmt, va_list ap) {
  vwarn_common(0, fmt, ap);
  exit(status);
}
void err(int status, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vwarn_common(1, fmt, ap);
  va_end(ap);
  exit(status);
}
void errx(int status, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vwarn_common(0, fmt, ap);
  va_end(ap);
  exit(status);
}
