/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_env.c - the environment: environ, getenv, setenv, unsetenv, putenv,
 * clearenv, secure_getenv.
 *
 * environ is a UTF-8 copy of the Windows environment made at startup. PATH
 * is converted to the POSIX form ("/c/x:/d/y") so programs that split it at
 * ':' work; it is converted back for child processes (__px_env_block). HOME
 * is set from USERPROFILE (as "C:/Users/name") when it is missing. Variables
 * whose name starts with '=' (per-drive current directories) are left out.
 * Changes are also made with SetEnvironmentVariableW, so code that reads the
 * Windows environment sees them. */
#include <stdlib.h>
#include <string.h>
#include "px_internal.h"

char **environ;
static char **env_owned;    /* the array we allocated (environ may be replaced) */
static size_t env_cap;
static SRWLOCK envlock;
static INIT_ONCE env_once;
/* While the vfork-style child runs, changes are not mirrored to Win32. */
int __px_env_nowin32;

static int is_path_name(const char *s, size_t n) {
  return n == 4 && (s[0] == 'P' || s[0] == 'p') && (s[1] == 'A' || s[1] == 'a') &&
         (s[2] == 'T' || s[2] == 't') && (s[3] == 'H' || s[3] == 'h');
}

static size_t env_count(void) {
  size_t n = 0;
  if (environ)
    while (environ[n])
      n++;
  return n;
}

/* Makes environ an array we own with room for one more entry. */
static int env_reserve(size_t want) {
  size_t n = env_count();
  if (environ != env_owned || n + want + 1 > env_cap) {
    size_t cap = (n + want + 1) * 2 + 16;
    char **a = malloc(cap * sizeof(char *));
    if (!a) {
      errno = ENOMEM;
      return -1;
    }
    for (size_t i = 0; i < n; i++)
      a[i] = environ[i];
    a[n] = NULL;
    if (env_owned == environ)
      free(env_owned);
    environ = env_owned = a;
    env_cap = cap;
  }
  return 0;
}

static void env_push(char *s) {
  size_t n = env_count();
  environ[n] = s;
  environ[n + 1] = NULL;
}

static BOOL env_init_once(PINIT_ONCE o, PVOID p, PVOID *c) {
  (void)o;
  (void)p;
  (void)c;
  if (environ)   /* set up already (e.g. by a program that assigned it) */
    return TRUE;
  px_wchar *blk = GetEnvironmentStringsW();
  env_cap = 64;
  env_owned = environ = calloc(env_cap, sizeof(char *));
  if (!environ)
    return TRUE;
  int have_home = 0;
  if (blk) {
    for (px_wchar *w = blk; *w; w += __px_wlen(w) + 1) {
      if (w[0] == '=')
        continue;
      char *s = __px_w_to_utf8(w);
      if (!s)
        continue;
      char *eq = strchr(s, '=');
      if (eq && is_path_name(s, eq - s)) {
        char *conv = __px_pathlist_to_posix(eq + 1);
        if (conv) {
          char *t = malloc(5 + strlen(conv) + 1);
          if (t) {
            memcpy(t, "PATH=", 5);
            strcpy(t + 5, conv);
            free(s);
            s = t;
          }
          free(conv);
        }
      }
      if (eq && eq - s == 4 && !strncmp(s, "HOME", 4))
        have_home = 1;
      if (env_reserve(1) == 0)
        env_push(s);
    }
    FreeEnvironmentStringsW(blk);
  }
  if (!have_home) {
    px_wchar prof[MAX_PATH + 1];
    DWORD n = GetEnvironmentVariableW(u"USERPROFILE", prof, MAX_PATH + 1);
    if (n > 0 && n <= MAX_PATH) {
      char *h = __px_path_from_w(prof);
      if (h) {
        char *t = malloc(5 + strlen(h) + 1);
        if (t) {
          memcpy(t, "HOME=", 5);
          strcpy(t + 5, h);
          if (env_reserve(1) == 0)
            env_push(t);
        }
        free(h);
      }
    }
  }
  return TRUE;
}

void __px_env_init(void) {
  InitOnceExecuteOnce(&env_once, env_init_once, NULL, NULL);
}

static char *find(const char *name, size_t n, size_t *idx) {
  if (!environ)
    return NULL;
  for (size_t i = 0; environ[i]; i++) {
    if (!strncmp(environ[i], name, n) && environ[i][n] == '=') {
      if (idx)
        *idx = i;
      return environ[i];
    }
  }
  return NULL;
}

char *getenv(const char *name) {
  __px_env_init();
  size_t n = strlen(name);
  if (!n || strchr(name, '='))
    return NULL;
  AcquireSRWLockShared(&envlock);
  char *e = find(name, n, NULL);
  ReleaseSRWLockShared(&envlock);
  return e ? e + n + 1 : NULL;
}

char *secure_getenv(const char *name) {
  return getenv(name);
}

/* Mirrors NAME=value (or removal) into the Win32 environment. */
static void mirror(const char *name, size_t n, const char *value) {
  if (__px_env_nowin32)
    return;
  char *nm = malloc(n + 1);
  if (!nm)
    return;
  memcpy(nm, name, n);
  nm[n] = 0;
  px_wchar *wn = __px_utf8_to_w(nm);
  px_wchar *wv = NULL;
  if (value) {
    if (is_path_name(name, n)) {
      char *conv = __px_pathlist_to_win(value);
      wv = conv ? __px_utf8_to_w(conv) : NULL;
      free(conv);
    } else {
      wv = __px_utf8_to_w(value);
    }
  }
  if (wn)
    SetEnvironmentVariableW(wn, wv);
  free(nm);
  free(wn);
  free(wv);
}

/* Puts s ("NAME=value", taken over unless keep) in place of NAME. */
static int env_put(char *s, size_t n) {
  size_t idx;
  if (find(s, n, &idx)) {
    if (env_reserve(0) < 0)
      return -1;
    environ[idx] = s;   /* the old string may still be referenced: leaked */
  } else {
    if (env_reserve(1) < 0)
      return -1;
    env_push(s);
  }
  return 0;
}

int setenv(const char *name, const char *value, int overwrite) {
  __px_env_init();
  size_t n = name ? strlen(name) : 0;
  if (!n || strchr(name, '=')) {
    errno = EINVAL;
    return -1;
  }
  AcquireSRWLockExclusive(&envlock);
  if (!overwrite && find(name, n, NULL)) {
    ReleaseSRWLockExclusive(&envlock);
    return 0;
  }
  size_t vl = strlen(value);
  char *s = malloc(n + vl + 2);
  if (!s) {
    ReleaseSRWLockExclusive(&envlock);
    errno = ENOMEM;
    return -1;
  }
  memcpy(s, name, n);
  s[n] = '=';
  memcpy(s + n + 1, value, vl + 1);
  int r = env_put(s, n);
  ReleaseSRWLockExclusive(&envlock);
  if (r < 0) {
    free(s);
    return -1;
  }
  mirror(name, n, value);
  return 0;
}

int putenv(char *s) {
  __px_env_init();
  char *eq = strchr(s, '=');
  if (!eq)
    return unsetenv(s);
  size_t n = eq - s;
  if (!n) {
    errno = EINVAL;
    return -1;
  }
  AcquireSRWLockExclusive(&envlock);
  int r = env_put(s, n);
  ReleaseSRWLockExclusive(&envlock);
  if (r == 0)
    mirror(s, n, eq + 1);
  return r;
}

int unsetenv(const char *name) {
  __px_env_init();
  size_t n = name ? strlen(name) : 0;
  if (!n || strchr(name, '=')) {
    errno = EINVAL;
    return -1;
  }
  AcquireSRWLockExclusive(&envlock);
  size_t idx;
  if (find(name, n, &idx) && env_reserve(0) == 0) {
    size_t i = idx;
    do
      environ[i] = environ[i + 1];
    while (environ[i++]);
    /* remove later duplicates too */
    while (find(name, n, &idx)) {
      i = idx;
      do
        environ[i] = environ[i + 1];
      while (environ[i++]);
    }
  }
  ReleaseSRWLockExclusive(&envlock);
  mirror(name, n, NULL);
  return 0;
}

int clearenv(void) {
  __px_env_init();
  AcquireSRWLockExclusive(&envlock);
  size_t n = env_count();
  char **copy = malloc((n + 1) * sizeof(char *));
  if (copy) {
    memcpy(copy, environ, (n + 1) * sizeof(char *));
    if (env_reserve(0) == 0)
      environ[0] = NULL;
  }
  ReleaseSRWLockExclusive(&envlock);
  if (copy) {
    for (size_t i = 0; i < n; i++) {
      char *eq = strchr(copy[i], '=');
      if (eq)
        mirror(copy[i], eq - copy[i], NULL);
    }
    free(copy);
  }
  return 0;
}

/* ---- for children ---- */

static int cmp_w_ci(const px_wchar *a, const px_wchar *b) {
  for (;; a++, b++) {
    unsigned x = *a, y = *b;
    if (x >= 'a' && x <= 'z') x -= 32;
    if (y >= 'a' && y <= 'z') y -= 32;
    if (x == '=') x = 0;   /* compare names only */
    if (y == '=') y = 0;
    if (x != y || !x)
      return (int)x - (int)y;
  }
}

px_wchar *__px_env_block(char *const *envp) {
  __px_env_init();
  AcquireSRWLockShared(&envlock);
  if (!envp)
    envp = environ;
  size_t n = 0;
  while (envp && envp[n])
    n++;
  px_wchar **ws = calloc(n + 4, sizeof(px_wchar *));
  size_t cnt = 0, total = 1;
  int have_sysroot = 0;
  for (size_t i = 0; ws && i < n; i++) {
    const char *s = envp[i];
    const char *eq = strchr(s, '=');
    if (!eq || eq == s)
      continue;
    px_wchar *w;
    if (is_path_name(s, eq - s)) {
      char *conv = __px_pathlist_to_win(eq + 1);
      char *t = conv ? malloc(strlen(conv) + 6) : NULL;
      if (t) {
        memcpy(t, s, 5);   /* keep the name's case */
        strcpy(t + 5, conv);
      }
      w = t ? __px_utf8_to_w(t) : NULL;
      free(t);
      free(conv);
    } else {
      w = __px_utf8_to_w(s);
    }
    if (!w)
      continue;
    if (eq - s == 10 && !strncmp(s, "SYSTEMROOT", 10))
      have_sysroot = 1;
    if (eq - s == 10 && !strncmp(s, "SystemRoot", 10))
      have_sysroot = 1;
    ws[cnt++] = w;
    total += __px_wlen(w) + 1;
  }
  ReleaseSRWLockShared(&envlock);
  if (!ws)
    return NULL;
  /* Windows programs fail in odd ways without SystemRoot: keep it. */
  if (!have_sysroot) {
    px_wchar v[MAX_PATH + 12];
    memcpy(v, u"SystemRoot=", 11 * sizeof(px_wchar));
    DWORD k = GetEnvironmentVariableW(u"SystemRoot", v + 11, MAX_PATH);
    if (k > 0 && k < MAX_PATH) {
      ws[cnt] = __px_wdup(v);
      if (ws[cnt])
        total += __px_wlen(ws[cnt++]) + 1;
    }
  }
  /* sorted by name, case-insensitively, as Windows expects */
  for (size_t i = 1; i < cnt; i++) {
    px_wchar *x = ws[i];
    size_t j = i;
    while (j > 0 && cmp_w_ci(ws[j - 1], x) > 0) {
      ws[j] = ws[j - 1];
      j--;
    }
    ws[j] = x;
  }
  px_wchar *blk = malloc((total + 1) * sizeof(px_wchar));
  if (blk) {
    size_t o = 0;
    for (size_t i = 0; i < cnt; i++) {
      size_t l = __px_wlen(ws[i]);
      memcpy(blk + o, ws[i], (l + 1) * sizeof(px_wchar));
      o += l + 1;
    }
    if (!o)
      blk[o++] = 0;
    blk[o] = 0;
  }
  for (size_t i = 0; i < cnt; i++)
    free(ws[i]);
  free(ws);
  return blk;
}

char **__px_env_save(void) {
  __px_env_init();
  AcquireSRWLockShared(&envlock);
  size_t n = env_count();
  char **copy = malloc((n + 1) * sizeof(char *));
  if (copy) {
    for (size_t i = 0; i < n; i++)
      copy[i] = environ[i];   /* strings are never freed, sharing is safe */
    copy[n] = NULL;
  }
  ReleaseSRWLockShared(&envlock);
  return copy;
}

void __px_env_restore(char **saved) {
  if (!saved)
    return;
  AcquireSRWLockExclusive(&envlock);
  if (env_owned == environ)
    free(env_owned);
  size_t n = 0;
  while (saved[n])
    n++;
  environ = env_owned = saved;
  env_cap = n + 1;
  ReleaseSRWLockExclusive(&envlock);
}
