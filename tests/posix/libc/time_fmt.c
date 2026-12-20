/* posix-test: compare-host */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
int main(void) {
  setenv("TZ", "UTC", 1); tzset();
  time_t ts[] = {0, 86399, 951782400LL, 1000000000, 1234567890, 1700000000, 2147483647, 4102444800LL, -1, -86400, -2208988800LL, 253402300799LL, 1709164800};
  const char *specs = "aAbBcCdDeFgGhHIjmMnprRStTuUVwWxXyYzZ%";
  for (unsigned i = 0; i < sizeof ts / sizeof *ts; i++) {
    struct tm tm; gmtime_r(&ts[i], &tm); char o[256];
    printf("== %lld: %04d-%02d-%02d %02d:%02d:%02d wd=%d yd=%d\n", (long long)ts[i], tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, tm.tm_wday, tm.tm_yday);
    for (const char *p = specs; *p; p++) { char f[3] = {'%', *p, 0}; size_t n = strftime(o, sizeof o, f, &tm); printf("%s=[%s]%zu ", f, o, n); }
    printf("\n");
    const char *mods[] = {"%-d %-m %-H %_d %_H %05d %^a %^B %#a %Ey %Od %10Y %e|%k|%l|%P", "%s", "%C%y|%G-%V|%U|%W"};
    for (int m = 0; m < 3; m++) { size_t n = strftime(o, sizeof o, mods[m], &tm); printf("%zu [%s]\n", n, o); }
    time_t back = timegm(&tm); printf("timegm %d\n", back == ts[i]);
    time_t m2 = mktime(&tm); printf("mktime %d\n", m2 == ts[i]);
  }
  { char o[4]; struct tm tm; time_t t = 0; gmtime_r(&t, &tm); printf("%zu\n", strftime(o, 4, "%Y-%m", &tm)); printf("%zu\n", strftime(o, 5, "%Y-%m", &tm)); }
  { struct tm tm = {0}; tm.tm_year = 100; tm.tm_mon = 0; tm.tm_mday = 31 + 29 + 1; tm.tm_hour = 25; tm.tm_min = -5; timegm(&tm);
    printf("%04d-%02d-%02d %02d:%02d wd=%d yd=%d\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_wday, tm.tm_yday); }
  { time_t t = 1234567890; printf("%s", asctime(gmtime(&t))); printf("%s", ctime(&t)); }
  printf("%g\n", difftime(10, 4));
  /* time zones */
  const char *tzs[] = {"EST5EDT,M3.2.0,M11.1.0", "CET-1CEST,M3.5.0,M10.5.0/3", "PST8PDT", "JST-9", "<+0530>-5:30", "AEST-10AEDT,M10.1.0,M4.1.0/3", "UTC0"};
  time_t pts[] = {1700000000, 1710000000, 1720000000, 1730000000, 1741000000, 1000000000, 0, 1900000000};
  for (unsigned z = 0; z < sizeof tzs / sizeof *tzs; z++) {
    setenv("TZ", tzs[z], 1); tzset(); printf("TZ=%s\n", tzs[z]);
    for (unsigned i = 0; i < sizeof pts / sizeof *pts; i++) {
      struct tm tm; localtime_r(&pts[i], &tm); char o[128]; strftime(o, sizeof o, "%Y-%m-%d %H:%M:%S %z %Z", &tm);
      struct tm c = tm; time_t r = mktime(&c); printf("  %s isdst=%d off=%ld rt=%d\n", o, tm.tm_isdst, tm.tm_gmtoff, r == pts[i]);
    }
  }
  setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1); tzset();
  { struct tm tm = {0}; tm.tm_year = 124; tm.tm_mon = 2; tm.tm_mday = 10; tm.tm_hour = 2; tm.tm_min = 30; tm.tm_isdst = -1; time_t t = mktime(&tm); printf("gap %lld %d %d\n", (long long)t, tm.tm_hour, tm.tm_isdst); }
  { struct tm tm = {0}; tm.tm_year = 124; tm.tm_mon = 10; tm.tm_mday = 3; tm.tm_hour = 1; tm.tm_min = 30; tm.tm_isdst = 0; time_t t = mktime(&tm); printf("fold0 %lld\n", (long long)t); tm.tm_hour = 1; tm.tm_isdst = 1; tm.tm_mday=3; tm.tm_mon=10; t = mktime(&tm); printf("fold1 %lld\n", (long long)t); }
  printf("%ld %d\n", timezone, daylight); printf("%s %s\n", tzname[0], tzname[1]);
  printf("OK\n");
  return 0;
}
