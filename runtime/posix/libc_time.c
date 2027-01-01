/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_time.c - calendar arithmetic, time zones (POSIX TZ strings and the
 * Windows zone), mktime/timegm, strftime and strptime in the C/UTF-8 locale. */
#include <time.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include "libc_internal.h"

/* ---- civil calendar ---- */

static int is_leap(long y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static long long days_from_civil(long long y, int m, int d) {
  y -= m <= 2;
  long long era = (y >= 0 ? y : y - 399) / 400;
  long long yoe = y - era * 400;
  long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}
static void civil_from_days(long long z, long long *y, int *m, int *d) {
  z += 719468;
  long long era = (z >= 0 ? z : z - 146096) / 146097;
  long long doe = z - era * 146097;
  long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  long long yy = yoe + era * 400;
  long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  long long mp = (5 * doy + 2) / 153;
  *d = (int)(doy - (153 * mp + 2) / 5 + 1);
  *m = (int)(mp < 10 ? mp + 3 : mp - 9);
  *y = yy + (*m <= 2);
}
static long long floordiv(long long a, long long b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

static int month_len(long y, int m /*0-11*/) {
  static const int ml[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return m == 1 && is_leap(y) ? 29 : ml[m];
}

/* seconds since the epoch for a broken-down time interpreted as UTC, normalising out-of-range fields */
static int tm_to_utc_secs(const struct tm *tm, long long *out) {
  long long y = (long long)tm->tm_year + 1900;
  long long mon = tm->tm_mon;
  y += floordiv(mon, 12);
  mon -= floordiv(mon, 12) * 12;
  if (y > 2000000000LL || y < -2000000000LL) return -1;
  long long days = days_from_civil(y, (int)mon + 1, 1) + ((long long)tm->tm_mday - 1);
  *out = days * 86400 + (long long)tm->tm_hour * 3600 + (long long)tm->tm_min * 60 + tm->tm_sec;
  return 0;
}

static struct tm *gmtime_core(long long t, struct tm *tm) {
  long long days = floordiv(t, 86400);
  long long rem = t - days * 86400;
  long long y;
  int m, d;
  civil_from_days(days, &y, &m, &d);
  if (y - 1900 > INT_MAX || y - 1900 < INT_MIN) {
    errno = EOVERFLOW;
    return NULL;
  }
  tm->tm_year = (int)(y - 1900);
  tm->tm_mon = m - 1;
  tm->tm_mday = d;
  tm->tm_hour = (int)(rem / 3600);
  tm->tm_min = (int)(rem % 3600 / 60);
  tm->tm_sec = (int)(rem % 60);
  long long w = (days + 4) % 7;
  if (w < 0) w += 7;
  tm->tm_wday = (int)w;
  tm->tm_yday = (int)(days - days_from_civil(y, 1, 1));
  tm->tm_isdst = 0;
  return tm;
}

/* ---- time zones ---- */

struct tzrule {
  int type; /* 0 none, 1 Mm.w.d, 2 Jn, 3 n */
  int mon, week, wday, yday;
  long secs;
};
static struct {
  int init;
  char std[40], dst[40];
  long std_off, dst_off; /* seconds east of UTC */
  int has_dst;
  struct tzrule start, end;
  char *envcopy;
} tz;
static px_lock tz_lock;

char *tzname[2] = {(char *)"UTC", (char *)"UTC"};
long timezone;
int daylight;
char *__tzname[2];
long __timezone;
int __daylight;

static long rule_secs(const struct tzrule *r, long y) {
  long long days;
  switch (r->type) {
    case 1: {
      long long first = days_from_civil(y, r->mon, 1);
      int wd = (int)((first + 4) % 7);
      if (wd < 0) wd += 7;
      int d = 1 + ((r->wday - wd + 7) % 7) + (r->week - 1) * 7;
      while (d > month_len(y, r->mon - 1)) d -= 7;
      days = first + d - 1;
      break;
    }
    case 2: {
      int n = r->yday; /* 1..365, Feb 29 never counted */
      if (is_leap(y) && n >= 60) n++;
      days = days_from_civil(y, 1, 1) + n - 1;
      break;
    }
    default:
      days = days_from_civil(y, 1, 1) + r->yday;
  }
  return (long)(days * 86400 + r->secs);
}

static int parse_name(const char **pp, char *out) {
  const char *p = *pp;
  size_t n = 0;
  if (*p == '<') {
    p++;
    while (*p && *p != '>' && n < 39) out[n++] = *p++;
    if (*p != '>') return -1;
    p++;
  } else {
    while (isalpha((unsigned char)*p) && n < 39) out[n++] = *p++;
    if (n < 3) return -1;
  }
  out[n] = 0;
  *pp = p;
  return 0;
}
static int parse_hms(const char **pp, long *secs) {
  const char *p = *pp;
  int sign = 1;
  if (*p == '+') p++;
  else if (*p == '-') {
    sign = -1;
    p++;
  }
  if (!isdigit((unsigned char)*p)) return -1;
  long h = 0, m = 0, s = 0;
  while (isdigit((unsigned char)*p)) h = h * 10 + (*p++ - '0');
  if (*p == ':') {
    p++;
    while (isdigit((unsigned char)*p)) m = m * 10 + (*p++ - '0');
    if (*p == ':') {
      p++;
      while (isdigit((unsigned char)*p)) s = s * 10 + (*p++ - '0');
    }
  }
  *secs = sign * (h * 3600 + m * 60 + s);
  *pp = p;
  return 0;
}
static int parse_rule(const char **pp, struct tzrule *r) {
  const char *p = *pp;
  memset(r, 0, sizeof *r);
  if (*p == 'M') {
    p++;
    r->type = 1;
    int v[3], i;
    for (i = 0; i < 3; i++) {
      if (!isdigit((unsigned char)*p)) return -1;
      v[i] = 0;
      while (isdigit((unsigned char)*p)) v[i] = v[i] * 10 + (*p++ - '0');
      if (i < 2) {
        if (*p != '.') return -1;
        p++;
      }
    }
    r->mon = v[0];
    r->week = v[1];
    r->wday = v[2];
    if (r->mon < 1 || r->mon > 12 || r->week < 1 || r->week > 5 || r->wday > 6) return -1;
  } else if (*p == 'J') {
    p++;
    r->type = 2;
    if (!isdigit((unsigned char)*p)) return -1;
    while (isdigit((unsigned char)*p)) r->yday = r->yday * 10 + (*p++ - '0');
  } else if (isdigit((unsigned char)*p)) {
    r->type = 3;
    while (isdigit((unsigned char)*p)) r->yday = r->yday * 10 + (*p++ - '0');
  } else
    return -1;
  r->secs = 7200;
  if (*p == '/') {
    p++;
    long s;
    if (parse_hms(&p, &s)) return -1;
    r->secs = s;
  }
  *pp = p;
  return 0;
}

static void tz_set_utc(void) {
  strcpy(tz.std, "UTC");
  strcpy(tz.dst, "UTC");
  tz.std_off = tz.dst_off = 0;
  tz.has_dst = 0;
}

static int tz_parse_posix(const char *s) {
  const char *p = s;
  char std[40], dst[40];
  long off;
  if (parse_name(&p, std)) return -1;
  if (parse_hms(&p, &off)) return -1;
  strcpy(tz.std, std);
  tz.std_off = -off;
  tz.has_dst = 0;
  strcpy(tz.dst, std);
  tz.dst_off = tz.std_off;
  if (*p && *p != ',') {
    if (parse_name(&p, dst) == 0) {
      strcpy(tz.dst, dst);
      tz.has_dst = 1;
      tz.dst_off = tz.std_off + 3600;
      if (*p && *p != ',') {
        long doff;
        if (parse_hms(&p, &doff) == 0) tz.dst_off = -doff;
      }
      if (*p == ',') {
        p++;
        if (parse_rule(&p, &tz.start) || *p != ',') return -1;
        p++;
        if (parse_rule(&p, &tz.end)) return -1;
      } else {
        const char *d1 = "M3.2.0", *d2 = "M11.1.0";
        parse_rule(&d1, &tz.start);
        parse_rule(&d2, &tz.end);
      }
    }
  }
  return 0;
}

static const struct {
  const char *name, *posix;
} zone_map[] = {
  {"UTC", "UTC0"}, {"Etc/UTC", "UTC0"}, {"GMT", "GMT0"}, {"Etc/GMT", "GMT0"}, {"Zulu", "UTC0"},
  {"America/New_York", "EST5EDT,M3.2.0,M11.1.0"}, {"US/Eastern", "EST5EDT,M3.2.0,M11.1.0"},
  {"America/Chicago", "CST6CDT,M3.2.0,M11.1.0"}, {"US/Central", "CST6CDT,M3.2.0,M11.1.0"},
  {"America/Denver", "MST7MDT,M3.2.0,M11.1.0"}, {"US/Mountain", "MST7MDT,M3.2.0,M11.1.0"},
  {"America/Phoenix", "MST7"}, {"America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"},
  {"US/Pacific", "PST8PDT,M3.2.0,M11.1.0"}, {"America/Anchorage", "AKST9AKDT,M3.2.0,M11.1.0"},
  {"Pacific/Honolulu", "HST10"}, {"America/Toronto", "EST5EDT,M3.2.0,M11.1.0"},
  {"America/Sao_Paulo", "<-03>3"}, {"Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"},
  {"Europe/Dublin", "GMT0IST,M3.5.0/1,M10.5.0"}, {"Europe/Paris", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Europe/Berlin", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Madrid", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Europe/Rome", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Amsterdam", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Europe/Stockholm", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Vienna", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Europe/Zurich", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
  {"Europe/Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4"}, {"Europe/Kiev", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
  {"Europe/Moscow", "MSK-3"}, {"Asia/Dubai", "<+04>-4"}, {"Asia/Kolkata", "IST-5:30"},
  {"Asia/Calcutta", "IST-5:30"}, {"Asia/Bangkok", "<+07>-7"}, {"Asia/Shanghai", "CST-8"},
  {"Asia/Hong_Kong", "HKT-8"}, {"Asia/Singapore", "<+08>-8"}, {"Asia/Tokyo", "JST-9"},
  {"Asia/Seoul", "KST-9"}, {"Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
  {"Australia/Melbourne", "AEST-10AEDT,M10.1.0,M4.1.0/3"}, {"Australia/Brisbane", "AEST-10"},
  {"Australia/Perth", "AWST-8"}, {"Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
  {"Africa/Cairo", "EET-2"}, {"Africa/Johannesburg", "SAST-2"}, {"Africa/Lagos", "WAT-1"},
};

#ifdef __ANDOC_WINDOWS__
unsigned int GetDynamicTimeZoneInformation(void *info);

static const struct {
  const char *key, *std, *dst;
} win_abbr[] = {
  {"UTC", "UTC", "UTC"}, {"Greenwich Standard Time", "GMT", "GMT"}, {"GMT Standard Time", "GMT", "BST"},
  {"Pacific Standard Time", "PST", "PDT"}, {"Mountain Standard Time", "MST", "MDT"},
  {"US Mountain Standard Time", "MST", "MST"}, {"Central Standard Time", "CST", "CDT"},
  {"Eastern Standard Time", "EST", "EDT"}, {"Alaskan Standard Time", "AKST", "AKDT"},
  {"Hawaiian Standard Time", "HST", "HST"}, {"W. Europe Standard Time", "CET", "CEST"},
  {"Central Europe Standard Time", "CET", "CEST"}, {"Central European Standard Time", "CET", "CEST"},
  {"Romance Standard Time", "CET", "CEST"}, {"E. Europe Standard Time", "EET", "EEST"},
  {"GTB Standard Time", "EET", "EEST"}, {"FLE Standard Time", "EET", "EEST"},
  {"Russian Standard Time", "MSK", "MSK"}, {"India Standard Time", "IST", "IST"},
  {"China Standard Time", "CST", "CST"}, {"Tokyo Standard Time", "JST", "JST"},
  {"Korea Standard Time", "KST", "KST"}, {"AUS Eastern Standard Time", "AEST", "AEDT"},
  {"E. Australia Standard Time", "AEST", "AEST"}, {"W. Australia Standard Time", "AWST", "AWST"},
  {"New Zealand Standard Time", "NZST", "NZDT"}, {"South Africa Standard Time", "SAST", "SAST"},
  {"Singapore Standard Time", "SGT", "SGT"}, {"Taipei Standard Time", "CST", "CST"},
};

static void win_abbrev(const unsigned short *w, char *out, size_t cap) {
  size_t n = 0;
  int word = 1;
  for (; *w && n + 1 < cap; w++) {
    unsigned c = *w;
    if (c == ' ') {
      word = 1;
      continue;
    }
    if (word && c < 128 && isupper((int)c)) out[n++] = (char)c;
    word = 0;
  }
  if (n < 2) {
    strcpy(out, "UTC");
    return;
  }
  out[n] = 0;
}

static void tz_from_windows(void) {
  unsigned char info[432];
  memset(info, 0, sizeof info);
  unsigned int id = GetDynamicTimeZoneInformation(info);
  (void)id;
  int bias = *(int *)(info + 0);
  int sbias = *(int *)(info + 84);
  int dbias = *(int *)(info + 168);
  const unsigned short *stdname = (const unsigned short *)(info + 4);
  const unsigned short *dstname = (const unsigned short *)(info + 88);
  const unsigned short *key = (const unsigned short *)(info + 172);
  unsigned short *sd = (unsigned short *)(info + 68), *dd = (unsigned short *)(info + 152);
  /* SYSTEMTIME: year, month, dow, day, hour, minute, second, ms */
  tz.std_off = -(long)(bias + sbias) * 60;
  tz.has_dst = sd[1] != 0 && dd[1] != 0 && dbias != sbias;
  tz.dst_off = -(long)(bias + dbias) * 60;
  char kname[128];
  size_t k = 0;
  for (; key[k] && k < 127; k++) kname[k] = (char)key[k];
  kname[k] = 0;
  int found = 0;
  for (size_t i = 0; i < sizeof win_abbr / sizeof win_abbr[0]; i++)
    if (strcmp(win_abbr[i].key, kname) == 0) {
      strcpy(tz.std, win_abbr[i].std);
      strcpy(tz.dst, win_abbr[i].dst);
      found = 1;
    }
  if (!found) {
    win_abbrev(stdname, tz.std, sizeof tz.std);
    win_abbrev(dstname, tz.dst, sizeof tz.dst);
  }
  if (!tz.has_dst) {
    tz.dst_off = tz.std_off;
    strcpy(tz.dst, tz.std);
  } else {
    struct tzrule *rs = &tz.start, *re = &tz.end;
    memset(rs, 0, sizeof *rs);
    memset(re, 0, sizeof *re);
    rs->type = re->type = 1;
    rs->mon = dd[1];
    rs->wday = dd[2];
    rs->week = dd[3];
    rs->secs = dd[4] * 3600 + dd[5] * 60 + dd[6];
    re->mon = sd[1];
    re->wday = sd[2];
    re->week = sd[3];
    re->secs = sd[4] * 3600 + sd[5] * 60 + sd[6];
    if (rs->week < 1 || rs->week > 5 || re->week < 1 || re->week > 5) tz.has_dst = 0;
  }
}
#endif

static void tz_load(void) {
  const char *e = getenv("TZ");
  tz_set_utc();
#ifdef __ANDOC_WINDOWS__
  if (!e) {
    tz_from_windows();
    goto done;
  }
#else
  if (!e) goto done;
#endif
  {
    const char *s = e;
    if (*s == ':') s++;
    if (!*s) goto done;
    for (size_t i = 0; i < sizeof zone_map / sizeof zone_map[0]; i++)
      if (strcmp(zone_map[i].name, s) == 0) {
        tz_parse_posix(zone_map[i].posix);
        goto done;
      }
    if (tz_parse_posix(s) != 0) {
      tz_set_utc();
      /* unknown zone: keep the given name with UTC offsets, as glibc does for unreadable files */
      size_t n = 0;
      while (s[n] && s[n] != '/' && n < 39 && isalpha((unsigned char)s[n])) n++;
      if (n >= 3) {
        memcpy(tz.std, s, n);
        tz.std[n] = 0;
        strcpy(tz.dst, tz.std);
      }
    }
  }
done:
  tz.init = 1;
  tzname[0] = tz.std;
  tzname[1] = tz.dst;
  timezone = -tz.std_off;
  daylight = tz.has_dst;
  __tzname[0] = tz.std;
  __tzname[1] = tz.dst;
  __timezone = timezone;
  __daylight = daylight;
}

void tzset(void) {
  __lc_lock(&tz_lock);
  tz_load();
  __lc_unlock(&tz_lock);
}
static void tz_ensure(void) {
  if (!tz.init) {
    __lc_lock(&tz_lock);
    if (!tz.init) tz_load();
    __lc_unlock(&tz_lock);
  }
}

static int dst_active_utc(long long t) {
  if (!tz.has_dst) return 0;
  long long y;
  int m, d;
  civil_from_days(floordiv(t + tz.std_off, 86400), &y, &m, &d);
  long long s = rule_secs(&tz.start, (long)y) - tz.std_off;
  long long e = rule_secs(&tz.end, (long)y) - tz.dst_off;
  if (s < e) return t >= s && t < e;
  return t >= s || t < e;
}

/* ---- gmtime / localtime / mktime ---- */

struct tm *gmtime_r(const time_t *tp, struct tm *tm) {
  if (!gmtime_core(*tp, tm)) return NULL;
  tm->tm_gmtoff = 0;
  tm->tm_zone = "GMT";
  return tm;
}
struct tm *gmtime(const time_t *tp) {
  static _Thread_local struct tm buf;
  return gmtime_r(tp, &buf);
}

struct tm *localtime_r(const time_t *tp, struct tm *tm) {
  tz_ensure();
  long long t = *tp;
  int dst = dst_active_utc(t);
  long off = dst ? tz.dst_off : tz.std_off;
  if (!gmtime_core(t + off, tm)) return NULL;
  tm->tm_isdst = dst;
  tm->tm_gmtoff = off;
  tm->tm_zone = dst ? tz.dst : tz.std;
  return tm;
}
struct tm *localtime(const time_t *tp) {
  static _Thread_local struct tm buf;
  tzset();
  return localtime_r(tp, &buf);
}

time_t timegm(struct tm *tm) {
  long long t;
  if (tm_to_utc_secs(tm, &t)) {
    errno = EOVERFLOW;
    return -1;
  }
  struct tm out;
  if (!gmtime_core(t, &out)) return -1;
  tm->tm_year = out.tm_year;
  tm->tm_mon = out.tm_mon;
  tm->tm_mday = out.tm_mday;
  tm->tm_hour = out.tm_hour;
  tm->tm_min = out.tm_min;
  tm->tm_sec = out.tm_sec;
  tm->tm_wday = out.tm_wday;
  tm->tm_yday = out.tm_yday;
  tm->tm_isdst = 0;
  tm->tm_gmtoff = 0;
  tm->tm_zone = "GMT";
  return (time_t)t;
}

time_t mktime(struct tm *tm) {
  tz_ensure();
  long long tg;
  if (tm_to_utc_secs(tm, &tg)) {
    errno = EOVERFLOW;
    return -1;
  }
  int want = tm->tm_isdst;
  long long cs = tg - tz.std_off, cd = tg - tz.dst_off;
  int vs = !dst_active_utc(cs), vd = tz.has_dst && dst_active_utc(cd);
  long long t;
  if (vs && vd) t = want > 0 ? cd : (want == 0 ? cs : cd);
  else if (vs) t = cs;
  else if (vd) t = cd;
  else t = cs; /* skipped local time: interpret as standard time, which lands after the gap */
  if (t != (time_t)t) {
    errno = EOVERFLOW;
    return -1;
  }
  time_t tt = (time_t)t;
  struct tm out;
  if (!localtime_r(&tt, &out)) return -1;
  *tm = out;
  return tt;
}
time_t timelocal(struct tm *tm) { return mktime(tm); }

double difftime(time_t a, time_t b) { return (double)a - (double)b; }

clock_t clock(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return (clock_t)-1;
  return (clock_t)(ts.tv_sec * 1000000L + ts.tv_nsec / 1000);
}

int timespec_get(struct timespec *ts, int base) {
  if (base != TIME_UTC) return 0;
  return clock_gettime(CLOCK_REALTIME, ts) == 0 ? base : 0;
}

/* ---- asctime / ctime ---- */

static const char *const wdays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static const char *const mons[] = {"January", "February", "March", "April", "May", "June", "July",
                                   "August", "September", "October", "November", "December"};

char *asctime_r(const struct tm *tm, char *buf) {
  const char *wd = (tm->tm_wday >= 0 && tm->tm_wday <= 6) ? wdays[tm->tm_wday] : "???";
  const char *mn = (tm->tm_mon >= 0 && tm->tm_mon <= 11) ? mons[tm->tm_mon] : "???";
  if (snprintf(buf, 26, "%.3s %.3s%3d %.2d:%.2d:%.2d %d\n", wd, mn, tm->tm_mday, tm->tm_hour, tm->tm_min,
               tm->tm_sec, 1900 + tm->tm_year) >= 26) {
    errno = EOVERFLOW;
    return NULL;
  }
  return buf;
}
char *asctime(const struct tm *tm) {
  static _Thread_local char buf[32];
  return asctime_r(tm, buf);
}
char *ctime_r(const time_t *t, char *buf) {
  struct tm tm;
  if (!localtime_r(t, &tm)) return NULL;
  return asctime_r(&tm, buf);
}
char *ctime(const time_t *t) {
  static _Thread_local char buf[32];
  tzset();
  return ctime_r(t, buf);
}

/* ---- strftime ---- */

struct sf {
  char *s;
  size_t max, n;
  int overflow;
};
static void sf_put(struct sf *f, const char *p, size_t n) {
  if (f->n + n >= f->max) {
    f->overflow = 1;
    return;
  }
  memcpy(f->s + f->n, p, n);
  f->n += n;
}

static int iso_week(const struct tm *tm, long *year) {
  long y = tm->tm_year + 1900L;
  int wd = (tm->tm_wday + 6) % 7; /* Monday = 0 */
  int w = (tm->tm_yday - wd + 10) / 7;
  if (w < 1) {
    y--;
    int dec31_yday = is_leap(y) ? 365 : 364;
    int wd31 = ((wd - tm->tm_yday - 1) % 7 + 7) % 7; /* weekday of Dec 31 of previous year */
    w = (dec31_yday - wd31 + 10) / 7;
  } else if (w == 53) {
    int ylen = is_leap(y) ? 366 : 365;
    if (tm->tm_yday - wd + 3 >= ylen) {
      w = 1;
      y++;
    }
  }
  *year = y;
  return w;
}

static void sf_expand(struct sf *f, const char *fmt, const struct tm *tm);

static void sf_pad(struct sf *f, const char *txt, size_t len, int width, char padch, int upper, int lower) {
  char tmp[512];
  if (len >= sizeof tmp) len = sizeof tmp - 1;
  memcpy(tmp, txt, len);
  for (size_t i = 0; i < len; i++) {
    if (upper) tmp[i] = (char)toupper((unsigned char)tmp[i]);
    else if (lower) tmp[i] = (char)tolower((unsigned char)tmp[i]);
  }
  if (width > 0 && (size_t)width > len) {
    char pad[512];
    size_t pn = (size_t)width - len;
    if (pn > sizeof pad) pn = sizeof pad;
    memset(pad, padch, pn);
    /* zero padding of signed numbers goes after the sign */
    if (padch == '0' && len && (tmp[0] == '-' || tmp[0] == '+')) {
      sf_put(f, tmp, 1);
      sf_put(f, pad, pn);
      sf_put(f, tmp + 1, len - 1);
      return;
    }
    sf_put(f, pad, pn);
  }
  sf_put(f, tmp, len);
}

static void sf_expand(struct sf *f, const char *fmt, const struct tm *tm) {
  for (const char *p = fmt; *p && !f->overflow; p++) {
    if (*p != '%') {
      sf_put(f, p, 1);
      continue;
    }
    const char *start = p++;
    int flag_minus = 0, flag_under = 0, flag_zero = 0, flag_up = 0, flag_hash = 0;
    for (;; p++) {
      if (*p == '-') flag_minus = 1;
      else if (*p == '_') flag_under = 1;
      else if (*p == '0') flag_zero = 1;
      else if (*p == '^') flag_up = 1;
      else if (*p == '#') flag_hash = 1;
      else break;
    }
    int width = -1;
    if (isdigit((unsigned char)*p)) {
      width = 0;
      while (isdigit((unsigned char)*p)) width = width * 10 + (*p++ - '0');
    }
    if (*p == 'E' || *p == 'O') p++;
    char c = *p;
    if (!c) {
      sf_put(f, start, (size_t)(p - start));
      break;
    }
    char buf[128];
    const char *txt = buf;
    size_t len = 0;
    int is_num = 0;
    long numval = 0;
    int numdigits = 0;
    char defpad = '0';
    int upper = flag_up, lower = 0;
    switch (c) {
      case 'a': txt = (tm->tm_wday >= 0 && tm->tm_wday <= 6) ? wdays[tm->tm_wday] : "?"; len = tm->tm_wday >= 0 && tm->tm_wday <= 6 ? 3 : 1; if (flag_hash) upper = 1; break;
      case 'A': txt = (tm->tm_wday >= 0 && tm->tm_wday <= 6) ? wdays[tm->tm_wday] : "?"; len = strlen(txt); if (flag_hash) upper = 1; break;
      case 'b': case 'h': txt = (tm->tm_mon >= 0 && tm->tm_mon <= 11) ? mons[tm->tm_mon] : "?"; len = tm->tm_mon >= 0 && tm->tm_mon <= 11 ? 3 : 1; if (flag_hash) upper = 1; break;
      case 'B': txt = (tm->tm_mon >= 0 && tm->tm_mon <= 11) ? mons[tm->tm_mon] : "?"; len = strlen(txt); if (flag_hash) upper = 1; break;
      case 'p': txt = tm->tm_hour >= 12 ? "PM" : "AM"; len = 2; if (flag_hash) { upper = 0; lower = 1; } break;
      case 'P': txt = tm->tm_hour >= 12 ? "pm" : "am"; len = 2; break;
      case 'Z': txt = tm->tm_zone ? tm->tm_zone : ""; len = strlen(txt); if (flag_hash) lower = 1; break;
      case 'n': txt = "\n"; len = 1; break;
      case 't': txt = "\t"; len = 1; break;
      case '%': txt = "%"; len = 1; break;
      case 'c': case 'D': case 'F': case 'r': case 'R': case 'T': case 'x': case 'X': {
        const char *sub = c == 'c' ? "%a %b %e %H:%M:%S %Y" : c == 'D' ? "%m/%d/%y" : c == 'F' ? "%Y-%m-%d" :
                          c == 'r' ? "%I:%M:%S %p" : c == 'R' ? "%H:%M" : c == 'T' ? "%H:%M:%S" :
                          c == 'x' ? "%m/%d/%y" : "%H:%M:%S";
        char tmp2[256];
        struct sf g = {tmp2, sizeof tmp2, 0, 0};
        sf_expand(&g, sub, tm);
        memcpy(buf, tmp2, g.n);
        len = g.n;
        break;
      }
      case 'z': {
        if (tm->tm_isdst < 0) {
          len = 0;
          break;
        }
        long off = tm->tm_gmtoff;
        char sign = off < 0 ? '-' : '+';
        if (off < 0) off = -off;
        len = (size_t)sprintf(buf, "%c%02ld%02ld", sign, off / 3600, off % 3600 / 60);
        break;
      }
      case 's': {
        struct tm cp = *tm;
        len = (size_t)sprintf(buf, "%ld", (long)mktime(&cp));
        break;
      }
      case 'C': is_num = 1; { long y = tm->tm_year + 1900L; numval = (long)floordiv(y, 100); numdigits = 2; } break;
      case 'd': is_num = 1; numval = tm->tm_mday; numdigits = 2; break;
      case 'e': is_num = 1; numval = tm->tm_mday; numdigits = 2; defpad = ' '; break;
      case 'g': { long y; int w = iso_week(tm, &y); (void)w; is_num = 1; numval = (long)(y % 100 + 100) % 100; numdigits = 2; break; }
      case 'G': { long y; iso_week(tm, &y); is_num = 1; numval = y; numdigits = 1; break; }
      case 'H': is_num = 1; numval = tm->tm_hour; numdigits = 2; break;
      case 'I': is_num = 1; numval = tm->tm_hour % 12 ? tm->tm_hour % 12 : 12; numdigits = 2; break;
      case 'j': is_num = 1; numval = tm->tm_yday + 1; numdigits = 3; break;
      case 'k': is_num = 1; numval = tm->tm_hour; numdigits = 2; defpad = ' '; break;
      case 'l': is_num = 1; numval = tm->tm_hour % 12 ? tm->tm_hour % 12 : 12; numdigits = 2; defpad = ' '; break;
      case 'm': is_num = 1; numval = tm->tm_mon + 1; numdigits = 2; break;
      case 'M': is_num = 1; numval = tm->tm_min; numdigits = 2; break;
      case 'S': is_num = 1; numval = tm->tm_sec; numdigits = 2; break;
      case 'u': is_num = 1; numval = tm->tm_wday == 0 ? 7 : tm->tm_wday; numdigits = 1; break;
      case 'U': is_num = 1; numval = (tm->tm_yday + 7 - tm->tm_wday) / 7; numdigits = 2; break;
      case 'V': { long y; is_num = 1; numval = iso_week(tm, &y); numdigits = 2; break; }
      case 'w': is_num = 1; numval = tm->tm_wday; numdigits = 1; break;
      case 'W': is_num = 1; numval = (tm->tm_yday + 7 - (tm->tm_wday + 6) % 7) / 7; numdigits = 2; break;
      case 'y': is_num = 1; numval = (long)((tm->tm_year % 100 + 100) % 100); numdigits = 2; break;
      case 'Y': is_num = 1; numval = tm->tm_year + 1900L; numdigits = 1; break;
      default:
        /* unknown conversion: copy as written */
        sf_put(f, start, (size_t)(p - start + 1));
        continue;
    }
    if (is_num) {
      char padch = defpad;
      if (flag_under) padch = ' ';
      else if (flag_zero) padch = '0';
      int w = width >= 0 ? width : numdigits;
      if (flag_minus) w = 0;
      len = (size_t)sprintf(buf, "%ld", numval);
      sf_pad(f, buf, len, w, padch, 0, 0);
    } else {
      char padch = ' ';
      if (flag_zero && !flag_under) padch = '0';
      sf_pad(f, txt, len, flag_minus ? 0 : width, padch, upper, lower);
    }
  }
}

size_t strftime(char *restrict s, size_t max, const char *restrict fmt, const struct tm *restrict tm) {
  if (max == 0) return 0;
  struct sf f = {s, max, 0, 0};
  sf_expand(&f, fmt, tm);
  if (f.overflow) {
    if (max) s[0] = 0;
    return 0;
  }
  s[f.n] = 0;
  return f.n;
}
size_t strftime_l(char *restrict s, size_t max, const char *restrict fmt, const struct tm *restrict tm, locale_t l) {
  (void)l;
  return strftime(s, max, fmt, tm);
}

/* ---- strptime ---- */

static int match_name(const char **sp, const char *const *names, int n, int abbr_len) {
  const char *s = *sp;
  for (int i = 0; i < n; i++) {
    size_t l = strlen(names[i]);
    if (strncasecmp(s, names[i], l) == 0) {
      *sp = s + l;
      return i;
    }
  }
  for (int i = 0; i < n; i++)
    if (strncasecmp(s, names[i], (size_t)abbr_len) == 0) {
      *sp = s + abbr_len;
      return i;
    }
  return -1;
}
static int get_num(const char **sp, int lo, int hi, int maxdig, int *out) {
  const char *s = *sp;
  while (*s == ' ') s++;
  if (!isdigit((unsigned char)*s)) return -1;
  int v = 0, n = 0;
  while (isdigit((unsigned char)*s) && n < maxdig) {
    v = v * 10 + (*s++ - '0');
    n++;
  }
  if (v < lo || v > hi) return -1;
  *out = v;
  *sp = s;
  return 0;
}

struct ps {
  int have_I, is_pm, century, want_century, want_xday, have_wday, have_yday, have_mon, have_mday, have_uweek,
      have_wweek, week_no;
};

static const char *strptime_core(const char *s, const char *fmt, struct tm *tm, struct ps *st) {
  while (*fmt) {
    if (isspace((unsigned char)*fmt)) {
      while (isspace((unsigned char)*s)) s++;
      fmt++;
      continue;
    }
    if (*fmt != '%') {
      if (*s++ != *fmt++) return NULL;
      continue;
    }
    fmt++;
    while (*fmt == '-' || *fmt == '_' || *fmt == '0' || *fmt == '^' || *fmt == '#') fmt++;
    while (isdigit((unsigned char)*fmt)) fmt++;
    if (*fmt == 'E' || *fmt == 'O') fmt++;
    char c = *fmt++;
    int v;
    switch (c) {
      case '%': if (*s++ != '%') return NULL; break;
      case 'a': case 'A': {
        int i = match_name(&s, wdays, 7, 3);
        if (i < 0) return NULL;
        tm->tm_wday = i;
        st->have_wday = 1;
        break;
      }
      case 'b': case 'B': case 'h': {
        int i = match_name(&s, mons, 12, 3);
        if (i < 0) return NULL;
        tm->tm_mon = i;
        st->have_mon = 1;
        st->want_xday = 1;
        break;
      }
      case 'c': s = strptime_core(s, "%a %b %e %H:%M:%S %Y", tm, st); if (!s) return NULL; st->want_xday = 1; break;
      case 'C': if (get_num(&s, 0, 99, 2, &v)) return NULL; st->century = v; st->want_xday = 1; break;
      case 'd': case 'e': if (get_num(&s, 1, 31, 2, &v)) return NULL; tm->tm_mday = v; st->have_mday = 1; st->want_xday = 1; break;
      case 'F': s = strptime_core(s, "%Y-%m-%d", tm, st); if (!s) return NULL; st->want_xday = 1; break;
      case 'D': case 'x': s = strptime_core(s, "%m/%d/%y", tm, st); if (!s) return NULL; st->want_xday = 1; break;
      case 'k': case 'H': if (get_num(&s, 0, 23, 2, &v)) return NULL; tm->tm_hour = v; st->have_I = 0; break;
      case 'l': case 'I': if (get_num(&s, 1, 12, 2, &v)) return NULL; tm->tm_hour = v % 12; st->have_I = 1; break;
      case 'j': if (get_num(&s, 1, 366, 3, &v)) return NULL; tm->tm_yday = v - 1; st->have_yday = 1; break;
      case 'm': if (get_num(&s, 1, 12, 2, &v)) return NULL; tm->tm_mon = v - 1; st->have_mon = 1; st->want_xday = 1; break;
      case 'M': if (get_num(&s, 0, 59, 2, &v)) return NULL; tm->tm_min = v; break;
      case 'n': case 't': while (isspace((unsigned char)*s)) s++; break;
      case 'p': case 'P': {
        if (strncasecmp(s, "AM", 2) == 0) st->is_pm = 0;
        else if (strncasecmp(s, "PM", 2) == 0) st->is_pm = 1;
        else return NULL;
        s += 2;
        break;
      }
      case 'r': s = strptime_core(s, "%I:%M:%S %p", tm, st); if (!s) return NULL; break;
      case 'R': s = strptime_core(s, "%H:%M", tm, st); if (!s) return NULL; break;
      case 's': {
        char *e;
        errno = 0;
        long long t = strtoll(s, &e, 10);
        if (e == s) return NULL;
        time_t tt = (time_t)t;
        if (!localtime_r(&tt, tm)) return NULL;
        s = e;
        break;
      }
      case 'S': if (get_num(&s, 0, 61, 2, &v)) return NULL; tm->tm_sec = v; break;
      case 'T': case 'X': s = strptime_core(s, "%H:%M:%S", tm, st); if (!s) return NULL; break;
      case 'u': if (get_num(&s, 1, 7, 1, &v)) return NULL; tm->tm_wday = v % 7; st->have_wday = 1; break;
      case 'g': if (get_num(&s, 0, 99, 2, &v)) return NULL; break;
      case 'G': { while (isdigit((unsigned char)*s)) s++; break; }
      case 'U': if (get_num(&s, 0, 53, 2, &v)) return NULL; st->week_no = v; st->have_uweek = 1; break;
      case 'W': if (get_num(&s, 0, 53, 2, &v)) return NULL; st->week_no = v; st->have_wweek = 1; break;
      case 'V': if (get_num(&s, 0, 53, 2, &v)) return NULL; break;
      case 'w': if (get_num(&s, 0, 6, 1, &v)) return NULL; tm->tm_wday = v; st->have_wday = 1; break;
      case 'y': if (get_num(&s, 0, 99, 2, &v)) return NULL; tm->tm_year = v >= 69 ? v : v + 100; st->want_century = 1; st->want_xday = 1; break;
      case 'Y': {
        const char *q = s;
        int neg = 0;
        if (*q == '-') neg = 1, q++;
        if (!isdigit((unsigned char)*q)) return NULL;
        long y = 0;
        int nd = 0;
        while (isdigit((unsigned char)*q) && nd < 4) y = y * 10 + (*q++ - '0'), nd++;
        tm->tm_year = (int)((neg ? -y : y) - 1900);
        s = q;
        st->want_century = 0;
        st->want_xday = 1;
        break;
      }
      case 'Z': while (isalpha((unsigned char)*s)) s++; break;
      case 'z': {
        while (*s == ' ') s++;
        if (*s == 'Z') {
          s++;
          tm->tm_gmtoff = 0;
          break;
        }
        int sign;
        if (*s == '+') sign = 1;
        else if (*s == '-') sign = -1;
        else return NULL;
        s++;
        int n = 0, val = 0;
        while (n < 4 && (isdigit((unsigned char)*s) || (n == 2 && *s == ':'))) {
          if (*s == ':') {
            s++;
            continue;
          }
          val = val * 10 + (*s++ - '0');
          n++;
        }
        if (n == 2) val *= 100;
        else if (n != 4) return NULL;
        if (val % 100 >= 60) return NULL;
        tm->tm_gmtoff = sign * ((val / 100) * 3600 + (val % 100) * 60);
        break;
      }
      default: return NULL;
    }
  }
  return s;
}

char *strptime(const char *restrict s, const char *restrict fmt, struct tm *restrict tm) {
  struct ps st;
  memset(&st, 0, sizeof st);
  st.century = -1;
  const char *r = strptime_core(s, fmt, tm, &st);
  if (!r) return NULL;
  if (st.have_I && st.is_pm) tm->tm_hour += 12;
  if (!st.have_I && st.is_pm && 0) tm->tm_hour += 12;
  if (st.century != -1) {
    if (st.want_century) tm->tm_year = tm->tm_year % 100 + (st.century - 19) * 100;
    else tm->tm_year = (st.century - 19) * 100;
  }
  if (st.want_xday && !st.have_wday) {
    if (!(st.have_mon && st.have_mday) && st.have_yday) {
      int t_mon = 0;
      while (t_mon < 12 && tm->tm_yday >= (int)(days_from_civil(tm->tm_year + 1900L, t_mon + 2 > 12 ? 1 : t_mon + 2, 1) - days_from_civil(tm->tm_year + 1900L, 1, 1)) + (t_mon + 2 > 12 ? (is_leap(tm->tm_year + 1900L) ? 366 : 365) : 0)) t_mon++;
      if (!st.have_mon) tm->tm_mon = t_mon;
      if (!st.have_mday) tm->tm_mday = tm->tm_yday - (int)(days_from_civil(tm->tm_year + 1900L, tm->tm_mon + 1, 1) - days_from_civil(tm->tm_year + 1900L, 1, 1)) + 1;
      st.have_mon = st.have_mday = 1;
    }
    long long d = days_from_civil(tm->tm_year + 1900LL, tm->tm_mon + 1, tm->tm_mday);
    long long w = (d + 4) % 7;
    tm->tm_wday = (int)(w < 0 ? w + 7 : w);
  }
  if (st.want_xday && !st.have_yday)
    tm->tm_yday = (int)(days_from_civil(tm->tm_year + 1900LL, tm->tm_mon + 1, tm->tm_mday) - days_from_civil(tm->tm_year + 1900LL, 1, 1));
  return (char *)r;
}
