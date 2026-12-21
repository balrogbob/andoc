/* sys/utsname.h - system name (POSIX layer). sysname is "Windows". */
#ifndef _SYS_UTSNAME_H
#define _SYS_UTSNAME_H 1

#define _UTSNAME_LENGTH 65
struct utsname {
  char sysname[65];
  char nodename[65];
  char release[65];
  char version[65];
  char machine[65];
  char domainname[65];
};

#ifdef __cplusplus
extern "C" {
#endif
int uname(struct utsname *buf);
#ifdef __cplusplus
}
#endif
#endif
