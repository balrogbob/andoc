/* strfrom.c - strfromd, strfromf and strfroml, through snprintf. */
#include "c23.h"

C23_EXTERN int snprintf(char *restrict, size_t, const char *restrict, ...);

/* Copies "%[.digits]conv" to out with the length modifier len ("" or "L"),
 * or returns 0 for a format the standard does not allow. */
static int convert_format(char *out, size_t size, const char *format, const char *len) {
  size_t n = 0;
  if (*format != '%')
    return 0;
  out[n++] = *format++;
  if (*format == '.')
    do {
      if (n + 4 > size)
        return 0;
      out[n++] = *format++;
    } while (*format >= '0' && *format <= '9');
  char c = *format;
  if ((c != 'a' && c != 'A' && c != 'e' && c != 'E' && c != 'f' && c != 'F' && c != 'g' &&
       c != 'G') || format[1])
    return 0;
  if (*len)
    out[n++] = *len;
  out[n++] = c;
  out[n] = 0;
  return 1;
}

int strfromd(char *restrict s, size_t n, const char *restrict format, double fp) {
  char f[64];
  if (!convert_format(f, sizeof(f), format, ""))
    return -1;
  return snprintf(s, n, f, fp);
}
int strfromf(char *restrict s, size_t n, const char *restrict format, float fp) {
  return strfromd(s, n, format, (double)fp);
}
int strfroml(char *restrict s, size_t n, const char *restrict format, long double fp) {
  char f[64];
  if (!convert_format(f, sizeof(f), format, "L"))
    return -1;
  return snprintf(s, n, f, fp);
}
