/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_desk.c - BX: the user's desktop settings as X resources.
 *
 * Toolkits and Xft take the font resolution, antialiasing and cursor size
 * from the root's RESOURCE_MANAGER property, as a desktop session's xrdb
 * would have set them. BX fills it from the Windows settings and keeps it
 * current; what a client puts there itself (xrdb) is left alone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

typedef LONG HRESULT;
HANDLE MonitorFromPoint(POINT at, DWORD flags);

#define SPI_GETFONTSMOOTHING_ 0x004A
#define SPI_GETFONTSMOOTHINGTYPE_ 0x200A
#define SPI_GETFONTSMOOTHINGORIENTATION_ 0x2012

enum { NKEYS = 6 };
static const char *const keys[NKEYS] = {"Xft.dpi",      "Xft.antialias", "Xft.hinting",
                                        "Xft.hintstyle", "Xft.rgba",      "Xcursor.size"};
static char last[NKEYS][16];   /* the values BX wrote */
static int cur_dpi;

/* the primary monitor's DPI */
int __bx_desk_dpi(void) {
  int dpi = 96;
  HDC dc = GetDC(NULL);
  if (dc) {
    int d = GetDeviceCaps(dc, LOGPIXELSX);
    if (d > 0)
      dpi = d;
    ReleaseDC(NULL, dc);
  }
  /* the device context has the DPI of the login; a change since then shows
   * only here (Windows 8.1 and later) */
  HMODULE m = LoadLibraryA("shcore.dll");
  HRESULT (*get)(HANDLE, int, UINT *, UINT *) =
      m ? (HRESULT(*)(HANDLE, int, UINT *, UINT *))GetProcAddress(m, "GetDpiForMonitor") : NULL;
  POINT o = {0, 0};
  UINT x = 0, y = 0;
  if (get && get(MonitorFromPoint(o, 1), 0, &x, &y) == 0 && x >= 48 && x <= 960)   /* primary; effective DPI */
    dpi = (int)x;
  return dpi;
}

static void current(char v[NKEYS][16]) {
  BOOL smooth = TRUE;
  UINT type = 2, order = 1;
  SystemParametersInfoW(SPI_GETFONTSMOOTHING_, 0, &smooth, 0);
  if (!SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE_, 0, &type, 0))
    type = 1;
  if (!SystemParametersInfoW(SPI_GETFONTSMOOTHINGORIENTATION_, 0, &order, 0))
    order = 1;
  int size = GetSystemMetrics(SM_CXCURSOR);
  snprintf(v[0], 16, "%d", cur_dpi);
  snprintf(v[1], 16, "%d", smooth ? 1 : 0);
  snprintf(v[2], 16, "1");
  snprintf(v[3], 16, "%s", smooth ? "hintslight" : "hintfull");
  snprintf(v[4], 16, "%s", !smooth || type != 2 ? "none" : order ? "rgb" : "bgr");   /* 2: ClearType */
  /* a Windows cursor's image is about 3/4 of its size, an X theme's all of it */
  snprintf(v[5], 16, "%d", (size > 0 ? size : 32) * 3 / 4);
}

/* writes the property: lines that hold BX's own last values change, missing
 * keys are added (the first time only), everything else stays */
static void update(void) {
  char v[NKEYS][16];
  current(v);
  int first = !last[0][0], had[NKEYS] = {0};
  bx_prop *p = __bx_prop_find(__bx.root, BX_ATOM_RESOURCE_MANAGER);
  size_t n = p && p->format == 8 ? p->nbytes : 0, o = 0;
  char *out = malloc(n + NKEYS * 40 + 1);
  if (!out)
    return;
  for (size_t i = 0; i < n;) {
    const char *s = (const char *)p->data + i;
    size_t l = 0;
    while (i + l < n && s[l] != '\n')
      l++;
    i += l + 1;
    int k = 0;
    for (; k < NKEYS; k++) {
      size_t kl = strlen(keys[k]);
      if (l > kl && !memcmp(s, keys[k], kl) && s[kl] == ':')
        break;
    }
    if (k < NKEYS) {
      size_t a = strlen(keys[k]) + 1;
      had[k] = 1;
      while (a < l && (s[a] == ' ' || s[a] == '\t'))
        a++;
      if (last[k][0] && l - a == strlen(last[k]) && !memcmp(s + a, last[k], l - a)) {
        o += (size_t)sprintf(out + o, "%s:\t%s\n", keys[k], v[k]);
        continue;
      }
    }
    memcpy(out + o, s, l);
    o += l;
    out[o++] = '\n';
  }
  for (int k = 0; k < NKEYS; k++)
    if (!had[k] && first)
      o += (size_t)sprintf(out + o, "%s:\t%s\n", keys[k], v[k]);
  memcpy(last, v, sizeof last);
  if (!p || p->nbytes != o || memcmp(p->data, out, o))
    __bx_prop_set(__bx.root, BX_ATOM_RESOURCE_MANAGER, BX_ATOM_STRING, 8, out, (uint32_t)o, 1);
  free(out);
}

void __bx_desk_init(void) {
  cur_dpi = __bx_desk_dpi();
  update();
}

/* WM_SETTINGCHANGE, or WM_DPICHANGED with the new DPI: the resources follow
 * the monitor the user works on */
void __bx_desk_changed(int dpi) {
  if (dpi > 0)
    cur_dpi = dpi;
  update();
}
