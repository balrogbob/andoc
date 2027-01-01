/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_locale.c - setlocale, localeconv, newlocale/uselocale, nl_langinfo.
 * Only the "C"/"POSIX" locale and UTF-8 variants of it exist: every category
 * keeps its name so setlocale can report it, but behaviour is the same. */
#include <locale.h>
#include <langinfo.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include "libc_internal.h"

int __lc_utf8_locale = 1;

#define NCAT 13
static const char *const cat_names[NCAT] = {
  "LC_CTYPE", "LC_NUMERIC", "LC_TIME", "LC_COLLATE", "LC_MONETARY", "LC_MESSAGES", "LC_ALL",
  "LC_PAPER", "LC_NAME", "LC_ADDRESS", "LC_TELEPHONE", "LC_MEASUREMENT", "LC_IDENTIFICATION",
};
static char cat_val[NCAT][48] = {"C", "C", "C", "C", "C", "C", "C", "C", "C", "C", "C", "C", "C"};
static char all_buf[NCAT * 64];

static int valid_name(const char *n) {
  if (!n[0] || strcmp(n, "C") == 0 || strcmp(n, "POSIX") == 0) return 1;
  size_t l = strlen(n);
  if (l >= 48) return 0;
  const char *dot = strchr(n, '.');
  if (dot) {
    const char *cs = dot + 1;
    return strncasecmp(cs, "utf-8", 5) == 0 || strncasecmp(cs, "utf8", 4) == 0;
  }
  return 0;
}

static const char *env_locale(int cat) {
  const char *v = getenv("LC_ALL");
  if (!v || !*v) v = getenv(cat_names[cat]);
  if (!v || !*v) v = getenv("LANG");
  if (!v || !*v) return "C";
  return v;
}

static const char *compose_all(void) {
  int same = 1;
  for (int i = 1; i < NCAT; i++)
    if (i != LC_ALL && strcmp(cat_val[i], cat_val[0]) != 0) same = 0;
  if (same) return cat_val[0];
  char *p = all_buf;
  for (int i = 0; i < NCAT; i++) {
    if (i == LC_ALL) continue;
    if (p != all_buf) *p++ = ';';
    p += sprintf(p, "%s=%s", cat_names[i], cat_val[i]);
  }
  return all_buf;
}

char *setlocale(int cat, const char *name) {
  if (cat < 0 || cat > LC_IDENTIFICATION) return NULL;
  if (!name) return (char *)(cat == LC_ALL ? compose_all() : cat_val[cat]);
  if (cat == LC_ALL) {
    if (strchr(name, ';')) {
      /* composite "LC_X=a;LC_Y=b" */
      char tmp[NCAT][48];
      for (int i = 0; i < NCAT; i++) strcpy(tmp[i], cat_val[i]);
      const char *p = name;
      while (*p) {
        const char *eq = strchr(p, '=');
        const char *semi = strchr(p, ';');
        if (!eq) return NULL;
        size_t kl = (size_t)(eq - p);
        size_t vl = semi ? (size_t)(semi - eq - 1) : strlen(eq + 1);
        char val[48];
        if (vl >= sizeof val) return NULL;
        memcpy(val, eq + 1, vl);
        val[vl] = 0;
        int found = -1;
        for (int i = 0; i < NCAT; i++)
          if (i != LC_ALL && strlen(cat_names[i]) == kl && strncmp(cat_names[i], p, kl) == 0) found = i;
        if (found < 0 || !valid_name(val)) return NULL;
        strcpy(tmp[found], val);
        p = semi ? semi + 1 : eq + 1 + vl;
      }
      for (int i = 0; i < NCAT; i++) strcpy(cat_val[i], tmp[i]);
      return (char *)compose_all();
    }
    char val[NCAT][48];
    for (int i = 0; i < NCAT; i++) {
      if (i == LC_ALL) continue;
      const char *n = name[0] ? name : env_locale(i);
      if (!valid_name(n)) return NULL;
      strcpy(val[i], n);
    }
    for (int i = 0; i < NCAT; i++)
      if (i != LC_ALL) strcpy(cat_val[i], val[i][0] ? val[i] : "C");
    return (char *)compose_all();
  }
  const char *n = name[0] ? env_locale(cat) : name;
  if (!valid_name(n)) return NULL;
  strcpy(cat_val[cat], n);
  return cat_val[cat];
}

static struct lconv c_lconv = {
  (char *)".", (char *)"", (char *)"", (char *)"", (char *)"", (char *)"", (char *)"", (char *)"",
  (char *)"", (char *)"", CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
  CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
};
struct lconv *localeconv(void) { return &c_lconv; }

struct __locale_struct {
  int mask;
  char names[NCAT][48];
};
static struct __locale_struct c_locale = {0x7fbf};
static _Thread_local locale_t cur_locale = LC_GLOBAL_LOCALE;

locale_t newlocale(int mask, const char *name, locale_t base) {
  if (!valid_name(name)) {
    errno = ENOENT;
    return NULL;
  }
  struct __locale_struct *l = malloc(sizeof *l);
  if (!l) return NULL;
  if (base && base != LC_GLOBAL_LOCALE) *l = *base;
  else memset(l, 0, sizeof *l);
  l->mask |= mask;
  for (int i = 0; i < NCAT; i++)
    if (mask & (1 << i)) strcpy(l->names[i], name);
  if (base && base != LC_GLOBAL_LOCALE) free(base);
  return l;
}
locale_t duplocale(locale_t l) {
  if (l == LC_GLOBAL_LOCALE) return LC_GLOBAL_LOCALE;
  struct __locale_struct *n = malloc(sizeof *n);
  if (!n) return NULL;
  *n = *l;
  return n;
}
void freelocale(locale_t l) {
  if (l && l != LC_GLOBAL_LOCALE && l != &c_locale) free(l);
}
locale_t uselocale(locale_t l) {
  locale_t old = cur_locale;
  if (l) cur_locale = l;
  return old;
}

static const char *const days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static const char *const abdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char *const months[] = {"January", "February", "March", "April", "May", "June", "July",
                                     "August", "September", "October", "November", "December"};
static const char *const abmonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

char *nl_langinfo(nl_item i) {
  if (i >= ABDAY_1 && i <= ABDAY_7) return (char *)abdays[i - ABDAY_1];
  if (i >= DAY_1 && i <= DAY_7) return (char *)days[i - DAY_1];
  if (i >= ABMON_1 && i <= ABMON_12) return (char *)abmonths[i - ABMON_1];
  if (i >= MON_1 && i <= MON_12) return (char *)months[i - MON_1];
  switch (i) {
    case CODESET: return (char *)"UTF-8";
    case RADIXCHAR: return (char *)".";
    case THOUSEP: return (char *)"";
    case D_T_FMT: return (char *)"%a %b %e %H:%M:%S %Y";
    case D_FMT: return (char *)"%m/%d/%y";
    case T_FMT: return (char *)"%H:%M:%S";
    case T_FMT_AMPM: return (char *)"%I:%M:%S %p";
    case AM_STR: return (char *)"AM";
    case PM_STR: return (char *)"PM";
    case YESEXPR: return (char *)"^[yY]";
    case NOEXPR: return (char *)"^[nN]";
    case CRNCYSTR: return (char *)"-";
  }
  return (char *)"";
}
char *nl_langinfo_l(nl_item i, locale_t l) {
  (void)l;
  return nl_langinfo(i);
}
