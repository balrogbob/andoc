/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* grp.h - the group database (POSIX layer): one group, gid 1000, named
 * after the user, plus gid 0 "root". */
#ifndef _GRP_H
#define _GRP_H 1
#include <sys/types.h>

struct group {
  char *gr_name;
  char *gr_passwd;
  gid_t gr_gid;
  char **gr_mem;
};

#ifdef __cplusplus
extern "C" {
#endif
struct group *getgrnam(const char *name);
struct group *getgrgid(gid_t gid);
int getgrnam_r(const char *name, struct group *grp, char *buf, size_t len, struct group **result);
int getgrgid_r(gid_t gid, struct group *grp, char *buf, size_t len, struct group **result);
struct group *getgrent(void);
void setgrent(void);
void endgrent(void);
int getgrouplist(const char *user, gid_t group, gid_t *groups, int *ngroups);
int initgroups(const char *user, gid_t group);
#ifdef __cplusplus
}
#endif
#endif
