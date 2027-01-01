/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* langinfo.h - nl_langinfo for the built-in locales. */
#ifndef _LANGINFO_H
#define _LANGINFO_H 1
#include <features.h>
#include <locale.h>
typedef int nl_item;
#define CODESET 0
#define RADIXCHAR 1
#define THOUSEP 2
#define D_T_FMT 3
#define D_FMT 4
#define T_FMT 5
#define T_FMT_AMPM 6
#define AM_STR 7
#define PM_STR 8
#define ABDAY_1 9
#define ABDAY_2 10
#define ABDAY_3 11
#define ABDAY_4 12
#define ABDAY_5 13
#define ABDAY_6 14
#define ABDAY_7 15
#define DAY_1 16
#define DAY_2 17
#define DAY_3 18
#define DAY_4 19
#define DAY_5 20
#define DAY_6 21
#define DAY_7 22
#define ABMON_1 23
#define ABMON_2 24
#define ABMON_3 25
#define ABMON_4 26
#define ABMON_5 27
#define ABMON_6 28
#define ABMON_7 29
#define ABMON_8 30
#define ABMON_9 31
#define ABMON_10 32
#define ABMON_11 33
#define ABMON_12 34
#define MON_1 35
#define MON_2 36
#define MON_3 37
#define MON_4 38
#define MON_5 39
#define MON_6 40
#define MON_7 41
#define MON_8 42
#define MON_9 43
#define MON_10 44
#define MON_11 45
#define MON_12 46
#define ERA 47
#define ERA_D_FMT 48
#define ALT_DIGITS 49
#define ERA_D_T_FMT 50
#define ERA_T_FMT 51
#define YESEXPR 52
#define NOEXPR 53
#define CRNCYSTR 54
__BEGIN_DECLS
char *nl_langinfo(nl_item);
char *nl_langinfo_l(nl_item, locale_t);
__END_DECLS
#endif
