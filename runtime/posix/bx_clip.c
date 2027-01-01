/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_clip.c - BX: the clipboard bridge and files or text dropped from Windows.
 *
 * X to Windows. When a client becomes the owner of CLIPBOARD, BX asks it for
 * its TARGETS, then for its text, HTML and file list, and puts those on the
 * Windows clipboard as real data: they are still there when the program has
 * ended, however it ended. Images can be large and slow to convert, so they
 * are promised (delayed rendering) and fetched when a program pastes, or when
 * the client asks for SAVE_TARGETS before it exits.
 *
 * Windows to X. A ConvertSelection with no X owner is answered from the
 * Windows clipboard. Large contents go by INCR in both directions.
 *
 * Drag and drop. Windows with XdndAware get an OLE drop target; what is
 * dragged over them is offered with XDND version 5, BX being the source.
 *
 * Everything runs on the BX thread. Work that waits for a client is a job
 * advanced by __bx_clip_poll; only rendering a promised format waits inside,
 * serving the clients meanwhile. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"
#include "px_internal.h"

#define CLIP_WIN_ID 0x201u
#define INCR_LIMIT (1u << 20)    /* larger properties go in pieces ... */
#define INCR_CHUNK (256u << 10)  /* ... of this size */
#define EAGER_LIMIT (32u << 20)  /* larger text stays a promise */
#define TIMER_JOB 7
#define PATIENCE 1500            /* ms without progress before giving a client up */

#define CF_DIB_ 8
#define CF_HDROP_ 15
#define CF_DIBV5_ 17

typedef LONG HRESULT;
UINT RegisterClipboardFormatW(LPCWSTR name);
DWORD GetClipboardSequenceNumber(void);
int StretchDIBits(HDC dc, int x, int y, int w, int h, int sx, int sy, int sw, int sh, const void *bits, const BITMAPINFO *bi,
                  UINT usage, DWORD rop);
BOOL GdiFlush(void);
DWORD GetFullPathNameW(LPCWSTR name, DWORD n, LPWSTR buf, LPWSTR *file);

/* ---- atoms ---- */

#define CLIP_ATOMS(X)                                                                                                 \
  X(CLIPBOARD, "CLIPBOARD") X(UTF8, "UTF8_STRING") X(TEXT, "TEXT") X(TARGETS, "TARGETS") X(TIMESTAMP, "TIMESTAMP")    \
  X(MULTIPLE, "MULTIPLE") X(ATOM_PAIR, "ATOM_PAIR") X(INCR, "INCR") X(NULL_, "NULL")                                  \
  X(PLAIN_UTF8, "text/plain;charset=utf-8") X(PLAIN, "text/plain") X(HTML, "text/html") X(URIS, "text/uri-list")      \
  X(GNOME_FILES, "x-special/gnome-copied-files") X(PNG, "image/png") X(BMP, "image/bmp")                              \
  X(MANAGER, "CLIPBOARD_MANAGER") X(SAVE, "SAVE_TARGETS") X(SECRET, "x-kde-passwordManagerHint")                      \
  X(PROP0, "_BX_CLIPBOARD") X(PROP1, "_BX_CLIPBOARD_SYNC")                                                            \
  X(AWARE, "XdndAware") X(PROXY, "XdndProxy") X(DND_SEL, "XdndSelection") X(ENTER, "XdndEnter")                       \
  X(POSITION, "XdndPosition") X(STATUS, "XdndStatus") X(LEAVE, "XdndLeave") X(DROP, "XdndDrop")                       \
  X(FINISHED, "XdndFinished") X(TYPE_LIST, "XdndTypeList") X(COPY, "XdndActionCopy") X(LINK, "XdndActionLink")

enum {
#define X(id, name) C_##id,
  CLIP_ATOMS(X)
#undef X
  NCATOMS
};
static uint32_t catoms[NCATOMS];
#define CA(id) catoms[C_##id]

static bx_window *clipwin;
static UINT cf_html, cf_png, cf_exclude;

void __bx_clip_init(void) {
  static const char *const names[NCATOMS] = {
#define X(id, name) name,
      CLIP_ATOMS(X)
#undef X
  };
  for (int i = 0; i < NCATOMS; i++)
    catoms[i] = __bx_atom(names[i], (int)strlen(names[i]), 0);
  bx_window *w = calloc(1, sizeof *w);
  if (!w)
    return;
  w->d.r.id = CLIP_WIN_ID;
  w->d.r.type = BX_RES_WINDOW;
  w->d.is_window = 1;
  w->d.width = w->d.height = 1;
  w->x = w->y = -1;
  w->cls = 2;
  w->visual = __bx.root_visual;
  w->parent = __bx.root;   /* but not among its children */
  w->override_redirect = 1;
  w->win_gravity = 1;
  if (__bx_add(&w->d.r) < 0) {
    free(w);
    return;
  }
  clipwin = w;
  __bx_selection_own(CA(MANAGER), CLIP_WIN_ID);
}

static void formats_init(void) {
  if (!cf_html) {
    cf_html = RegisterClipboardFormatW((LPCWSTR)u"HTML Format");
    cf_png = RegisterClipboardFormatW((LPCWSTR)u"PNG");
    cf_exclude = RegisterClipboardFormatW((LPCWSTR)u"ExcludeClipboardContentFromMonitorProcessing");
  }
}

/* ---- conversions: Windows memory to X data ---- */

typedef struct blob {
  unsigned char *d;
  size_t n;
} blob;

static HGLOBAL global_of(const void *d, size_t n) {
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n ? n : 1);
  void *p = g ? GlobalLock(g) : NULL;
  if (!p) {
    if (g)
      GlobalFree(g);
    return NULL;
  }
  memcpy(p, d, n);
  GlobalUnlock(g);
  return g;
}

static blob x_text(const uint16_t *p, size_t bytes, int latin1) {
  blob b = {NULL, 0};
  size_t n = 0;
  while (n < bytes / 2 && p[n])
    n++;
  b.d = __bx_from_utf16(p, n, latin1, &b.n);
  return b;
}

/* a number after key in the header of "HTML Format" */
static long header_num(const char *s, size_t n, const char *key) {
  size_t k = strlen(key);
  for (size_t i = 0; i + k < n && i < 1024; i++)
    if (!memcmp(s + i, key, k)) {
      long v = 0;
      i += k;
      if (i >= n || s[i] < '0' || s[i] > '9')
        return -1;
      while (i < n && s[i] >= '0' && s[i] <= '9' && v < 1000000000)
        v = v * 10 + (s[i++] - '0');
      return v;
    }
  return -1;
}

static blob x_html(const char *s, size_t n) {
  /* the charset is said in the data: programs assume different ones */
  static const char meta[] = "<meta http-equiv=\"content-type\" content=\"text/html; charset=utf-8\">";
  blob b = {NULL, 0};
  long a = header_num(s, n, "StartFragment:"), e = header_num(s, n, "EndFragment:");
  if (a < 0 || e < a || (size_t)e > n) {
    a = header_num(s, n, "StartHTML:");
    e = header_num(s, n, "EndHTML:");
  }
  if (a < 0 || e < a || (size_t)e > n)
    return b;
  size_t m = sizeof meta - 1, l = (size_t)(e - a);
  b.d = malloc(m + l + 1);
  if (b.d) {
    memcpy(b.d, meta, m);
    memcpy(b.d + m, s + a, l);
    b.n = m + l;
  }
  return b;
}

/* the paths of a DROPFILES as file: URIs; gnome: the file manager's form */
static blob x_files(const unsigned char *g, size_t n, int gnome) {
  static const char hex[] = "0123456789ABCDEF";
  blob b = {NULL, 0};
  if (n < 20)
    return b;
  size_t off = bx_le32(g), cap = n * 9 + 64;   /* a unit is at most 3 bytes, each %XX */
  int wide = bx_le32(g + 16) != 0;
  if (off >= n || (off & 1))
    return b;
  if (!wide)
    cap *= 4;
  char *out = malloc(cap);
  if (!out)
    return b;
  size_t o = 0;
  if (gnome) {
    memcpy(out, "copy", 4);
    o = 4;
  }
  while (off + (wide ? 2 : 1) <= n) {
    size_t l = 0;
    uint16_t *w;
    if (wide) {
      const uint16_t *s = (const uint16_t *)(g + off);
      while (off + 2 * l + 2 <= n && s[l])
        l++;
      w = malloc((l + 1) * 2);
      if (w)
        memcpy(w, s, l * 2);
      off += 2 * (l + 1);
    } else {
      const char *s = (const char *)g + off;
      while (off + l < n && s[l])
        l++;
      w = malloc((l + 1) * 2);
      if (w && l)
        l = (size_t)MultiByteToWideChar(0, 0, s, (int)l, (LPWSTR)w, (int)l);
      while (off < n && g[off])
        off++;
      off++;
    }
    if (!w || !l) {
      free(w);
      break;
    }
    w[l] = 0;
    char *p = __px_path_from_w(w);
    free(w);
    if (!p)
      continue;
    if (o + strlen(p) * 3 + 32 > cap) {
      free(p);
      break;
    }
    if (gnome)
      out[o++] = '\n';
    const char *q = p;
    memcpy(out + o, "file://", 7);
    o += 7;
    if (q[0] && q[1] == ':') {   /* C:/x is /c/x here */
      out[o++] = '/';
      out[o++] = (char)(q[0] | 32);
      q += 2;
    } else if (q[0] == '/' && q[1] == '/') {
      q += 2;   /* a share: file://server/share */
    }
    for (; *q; q++) {
      unsigned char c = (unsigned char)*q;
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("/-_.~!$&'()*+,;=:@", c)) {
        out[o++] = (char)c;
      } else {
        out[o++] = '%';
        out[o++] = hex[c >> 4];
        out[o++] = hex[c & 15];
      }
    }
    if (!gnome) {
      out[o++] = '\r';
      out[o++] = '\n';
    }
    free(p);
  }
  b.d = (unsigned char *)out;
  b.n = o;
  return b;
}

/* where the pixels of a packed DIB start; 0 if it makes no sense */
static size_t dib_bits(const unsigned char *d, size_t n) {
  if (n < 40)
    return 0;
  const BITMAPINFOHEADER *h = (const BITMAPINFOHEADER *)d;
  size_t at = h->biSize, colors = h->biClrUsed;
  if (at < 40 || at > n || h->biWidth < 1 || !h->biHeight || h->biWidth > 32767 || h->biHeight > 32767 ||
      h->biHeight < -32767)
    return 0;
  if (h->biCompression == BI_BITFIELDS && at == 40)
    at += 12;
  if (!colors && h->biBitCount <= 8)
    colors = (size_t)1 << h->biBitCount;
  if (colors > 256)
    return 0;
  at += colors * 4;
  if (h->biCompression == BI_RGB || h->biCompression == BI_BITFIELDS) {
    size_t row = ((size_t)h->biWidth * h->biBitCount + 31) / 32 * 4;
    if (at + row * (size_t)abs(h->biHeight) > n)
      return 0;
  }
  return at < n ? at : 0;
}

static uint32_t *dib_argb(const unsigned char *d, size_t n, int *pw, int *ph, int *alpha) {
  size_t at = dib_bits(d, n);
  if (!at)
    return NULL;
  const BITMAPINFOHEADER *h = (const BITMAPINFOHEADER *)d;
  int w = h->biWidth, hh = abs(h->biHeight);
  size_t np = (size_t)w * (size_t)hh;
  uint32_t *px = malloc(np * 4);
  if (!px)
    return NULL;
  *pw = w;
  *ph = hh;
  *alpha = 0;
  uint32_t am = h->biSize >= 56 ? bx_le32(d + 52) : 0;
  int plain = h->biBitCount == 32 && (h->biCompression == BI_RGB ||
                                      (h->biCompression == BI_BITFIELDS && bx_le32(d + 40) == 0xff0000 &&
                                       bx_le32(d + 44) == 0xff00 && bx_le32(d + 48) == 0xff));
  if (plain) {
    uint32_t any = 0;
    for (int y = 0; y < hh; y++) {
      const unsigned char *s = d + at + (size_t)(h->biHeight > 0 ? hh - 1 - y : y) * (size_t)w * 4;
      memcpy(px + (size_t)y * (size_t)w, s, (size_t)w * 4);
    }
    if (am == 0xff000000u || !am)
      for (size_t i = 0; i < np; i++)
        any |= px[i] >> 24;
    /* many programs leave the fourth byte 0 and mean opaque */
    if (any)
      *alpha = 1;
  } else {
    /* GDI knows the other kinds */
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -hh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = dc ? CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    if (bm) {
      HGDIOBJ old = SelectObject(dc, bm);
      StretchDIBits(dc, 0, 0, w, hh, 0, 0, w, hh, d + at, (const BITMAPINFO *)d, DIB_RGB_COLORS, SRCCOPY);
      GdiFlush();
      memcpy(px, bits, np * 4);
      SelectObject(dc, old);
      DeleteObject(bm);
    }
    if (dc)
      DeleteDC(dc);
    if (!bm) {
      free(px);
      return NULL;
    }
  }
  if (!*alpha)
    for (size_t i = 0; i < np; i++)
      px[i] |= 0xff000000u;
  return px;
}

/* a BMP file from a packed DIB */
static blob x_bmp(const unsigned char *d, size_t n) {
  blob b = {NULL, 0};
  size_t at = dib_bits(d, n);
  if (!at || !(b.d = malloc(n + 14)))
    return b;
  memset(b.d, 0, 14);
  b.d[0] = 'B';
  b.d[1] = 'M';
  bx_put32le(b.d + 2, (uint32_t)(n + 14));
  bx_put32le(b.d + 10, (uint32_t)(at + 14));
  memcpy(b.d + 14, d, n);
  b.n = n + 14;
  return b;
}

/* ---- conversions: X data to Windows memory ---- */

static HGLOBAL w_text(const blob *b, int latin1) {
  uint16_t *w = __bx_to_utf16(b->d, b->n, latin1);
  if (!w)
    return NULL;
  size_t n = 0, lf = 0, o = 0;
  for (; w[n]; n++)
    lf += w[n] == '\n' && (n == 0 || w[n - 1] != '\r');
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (n + lf + 1) * 2);
  uint16_t *d = g ? GlobalLock(g) : NULL;
  if (d) {
    for (size_t i = 0; i < n; i++) {
      if (w[i] == '\n' && (i == 0 || w[i - 1] != '\r'))
        d[o++] = '\r';
      d[o++] = w[i];
    }
    d[o] = 0;
    GlobalUnlock(g);
  }
  free(w);
  return g;
}

static HGLOBAL w_html(const blob *b) {
  static const char head[] = "Version:0.9\r\nStartHTML:%010d\r\nEndHTML:%010d\r\nStartFragment:%010d\r\nEndFragment:%010d\r\n";
  static const char pre[] = "<html><body>\r\n<!--StartFragment-->", post[] = "<!--EndFragment-->\r\n</body></html>";
  const unsigned char *s = b->d;
  unsigned char *conv = NULL;
  size_t n = b->n;
  if (n >= 2 && ((s[0] == 0xff && s[1] == 0xfe) || (s[0] == 0xfe && s[1] == 0xff))) {
    /* some programs hand out UTF-16 */
    uint16_t *w = malloc(n);
    if (!w)
      return NULL;
    size_t k = n / 2 - 1;
    for (size_t i = 0; i < k; i++)
      w[i] = (uint16_t)(s[0] == 0xff ? s[2 * i + 2] | s[2 * i + 3] << 8 : s[2 * i + 3] | s[2 * i + 2] << 8);
    conv = __bx_from_utf16(w, k, 0, &n);
    free(w);
    s = conv;
    if (!s)
      return NULL;
  }
  while (n && !s[n - 1])
    n--;
  char *out = malloc(n + 400);
  HGLOBAL g = NULL;
  if (out) {
    int h = snprintf(out, 400, head, 0, 0, 0, 0);
    int a = h + (int)sizeof pre - 1, e = a + (int)n, end = e + (int)sizeof post - 1;
    snprintf(out, 400, head, h, end, a, e);
    memcpy(out + h, pre, sizeof pre - 1);
    memcpy(out + a, s, n);
    memcpy(out + e, post, sizeof post);   /* with the NUL */
    g = global_of(out, (size_t)end + 1);
    free(out);
  }
  free(conv);
  return g;
}

static int unhex(int c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* text/uri-list to a DROPFILES; NULL when no line is a local file */
static HGLOBAL w_files(const blob *b) {
  size_t cap = 0, o = 20;
  unsigned char *out = NULL;
  char *path = malloc(b->n + 1);
  if (!path)
    return NULL;
  for (size_t i = 0; i < b->n;) {
    size_t e = i;
    while (e < b->n && b->d[e] != '\r' && b->d[e] != '\n' && b->d[e])
      e++;
    const char *s = (const char *)b->d + i;
    size_t l = e - i;
    i = e + 1;
    if (l < 7 || memcmp(s, "file:/", 6))
      continue;
    s += 5;
    l -= 5;
    if (l >= 2 && s[1] == '/') {   /* an authority: this host, or a server */
      size_t k = 2;
      while (k < l && s[k] != '/')
        k++;
      if (k == 2 || (k == 11 && !memcmp(s + 2, "localhost", 9))) {
        s += k;
        l -= k;
      }
    }
    size_t p = 0;
    for (size_t k = 0; k < l; k++) {
      if (s[k] == '%' && k + 2 < l && unhex(s[k + 1]) >= 0 && unhex(s[k + 2]) >= 0) {
        path[p++] = (char)(unhex(s[k + 1]) << 4 | unhex(s[k + 2]));
        k += 2;
      } else {
        path[p++] = s[k];
      }
    }
    path[p] = 0;
    const char *q = path;
    if (q[0] == '/' && q[1] && q[2] == ':' && q[3] == '/')
      q++;   /* file:///C:/x */
    px_wchar *w = *q ? __px_path_w(q) : NULL;
    if (!w)
      continue;
    DWORD need = GetFullPathNameW((LPCWSTR)w, 0, NULL, NULL);
    if (o + ((size_t)need + 2) * 2 > cap) {
      cap = (o + ((size_t)need + 2) * 2) * 2;
      unsigned char *n = realloc(out, cap);
      if (!n) {
        free(w);
        break;
      }
      out = n;
    }
    DWORD got = GetFullPathNameW((LPCWSTR)w, need, (LPWSTR)(out + o), NULL);
    if (got && got < need)
      o += ((size_t)got + 1) * 2;
    free(w);
  }
  free(path);
  HGLOBAL g = NULL;
  if (o > 20) {
    memset(out, 0, 20);
    bx_put32le(out, 20);
    bx_put32le(out + 16, 1);   /* wide */
    out[o] = out[o + 1] = 0;
    g = global_of(out, o + 2);
  }
  free(out);
  return g;
}

/* a CF_DIBV5 with alpha from a PNG */
static HGLOBAL w_dib_from_png(const blob *b) {
  int w, h;
  uint32_t *px = __bx_png_decode(b->d, b->n, &w, &h);
  if (!px)
    return NULL;
  enum { HDR = 124 };
  size_t row = (size_t)w * 4;
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, HDR + row * (size_t)h);
  unsigned char *d = g ? GlobalLock(g) : NULL;
  if (d) {
    memset(d, 0, HDR);
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)d;
    bh->biSize = HDR;
    bh->biWidth = w;
    bh->biHeight = h;   /* bottom-up: the kind every program reads */
    bh->biPlanes = 1;
    bh->biBitCount = 32;
    bh->biCompression = BI_BITFIELDS;
    bh->biSizeImage = (DWORD)(row * (size_t)h);
    bx_put32le(d + 40, 0xff0000);
    bx_put32le(d + 44, 0xff00);
    bx_put32le(d + 48, 0xff);
    bx_put32le(d + 52, 0xff000000u);
    bx_put32le(d + 56, 0x73524742);   /* sRGB */
    bx_put32le(d + 108, 4);           /* LCS_GM_IMAGES */
    for (int y = 0; y < h; y++)
      memcpy(d + HDR + (size_t)(h - 1 - y) * row, px + (size_t)y * (size_t)w, row);
    GlobalUnlock(g);
  }
  free(px);
  return g;
}

/* a packed DIB from a BMP file */
static HGLOBAL w_dib_from_bmp(const blob *b) {
  if (b->n < 14 + 40 || b->d[0] != 'B' || b->d[1] != 'M')
    return NULL;
  const unsigned char *d = b->d + 14;
  size_t n = b->n - 14, at = dib_bits(d, n), off = bx_le32(b->d + 10);
  if (!at)
    return NULL;
  if (off == at + 14 || off < 14 + at || off >= b->n)
    return global_of(d, n);
  /* a gap before the pixels, which a packed DIB cannot have */
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, at + b->n - off);
  unsigned char *t = g ? GlobalLock(g) : NULL;
  if (t) {
    memcpy(t, d, at);
    memcpy(t + at, b->d + off, b->n - off);
    GlobalUnlock(g);
    if (!dib_bits(d, at + b->n - off)) {
      GlobalFree(g);
      return NULL;
    }
  }
  return g;
}

/* ---- fetching from an X owner ---- */

typedef struct fetch {
  int state;             /* 0 idle, 1 waiting for the notify, 2 receiving INCR, 3 done, 4 failed */
  uint32_t sel, target, prop;
  bx_client *client;
  uint32_t type;
  int format;
  blob data;
  size_t cap;
  DWORD last;            /* tick of the last progress */
} fetch;
static fetch fetches[2];   /* 0: the job in the background, 1: rendering now */

static struct {
  bx_client *client;
  uint32_t window;
} owners[2];             /* 0 CLIPBOARD, 1 PRIMARY: the X owners */

static int sel_index(uint32_t sel) {
  if (sel == CA(CLIPBOARD))
    return 0;
  if (sel == BX_ATOM_PRIMARY)
    return 1;
  return -1;
}

static int primary_bridged(void) {
  static int mode = -1;
  if (mode < 0) {
    const char *e = getenv("ANDOC_BX_PRIMARY");
    mode = e && *e == '1';
  }
  return mode;
}

static void fetch_reset(fetch *f) {
  free(f->data.d);
  memset(f, 0, sizeof *f);
}

static void fetch_start(fetch *f, int sel, uint32_t target) {
  fetch_reset(f);
  f->state = 4;
  if (!clipwin || !owners[sel].client || owners[sel].client->state != 1)
    return;
  f->sel = sel == 0 ? CA(CLIPBOARD) : BX_ATOM_PRIMARY;
  f->target = target;
  f->prop = f == &fetches[0] ? CA(PROP0) : CA(PROP1);
  f->client = owners[sel].client;
  f->last = GetTickCount();
  f->state = 1;
  __bx_prop_delete(clipwin, f->prop);
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_SelectionRequest;
  bx_put32le(ev + 4, __bx_time());
  bx_put32le(ev + 8, owners[sel].window);
  bx_put32le(ev + 12, CLIP_WIN_ID);
  bx_put32le(ev + 16, f->sel);
  bx_put32le(ev + 20, target);
  bx_put32le(ev + 24, f->prop);
  __bx_event(f->client, ev);
}

/* a SelectionNotify for BX's window */
void __bx_clip_selection_notify(const unsigned char *ev) {
  uint32_t sel = bx_le32(ev + 12), target = bx_le32(ev + 16), prop = bx_le32(ev + 20);
  for (int i = 1; i >= 0; i--) {
    fetch *f = &fetches[i];
    if (f->state != 1 || f->sel != sel || f->target != target || (prop && prop != f->prop))
      continue;
    f->last = GetTickCount();
    bx_prop *p = prop ? __bx_prop_find(clipwin, prop) : NULL;
    if (!p) {
      f->state = 4;
    } else if (p->type == CA(INCR)) {
      f->state = 2;
      __bx_prop_delete(clipwin, prop);   /* asks for the first piece */
    } else {
      f->type = p->type;
      f->format = p->format;
      f->data.d = p->data;   /* taken over */
      f->data.n = p->nbytes;
      p->data = NULL;
      p->nbytes = 0;
      f->state = 3;
      __bx_prop_delete(clipwin, prop);
    }
    return;
  }
}

static void fetch_poll(fetch *f) {
  if (f->state != 1 && f->state != 2)
    return;
  int alive = 0;
  for (int i = 1; i < BX_MAX_CLIENTS; i++)
    alive |= __bx.clients[i] == f->client;
  if (!alive || GetTickCount() - f->last > PATIENCE) {
    f->state = 4;
    return;
  }
  bx_prop *p = f->state == 2 ? __bx_prop_find(clipwin, f->prop) : NULL;
  if (!p)
    return;
  f->last = GetTickCount();
  if (!p->nbytes) {
    f->state = 3;
  } else {
    if (f->data.n + p->nbytes > f->cap) {
      size_t c = (f->data.n + p->nbytes) * 2;
      unsigned char *n = c < 1u << 30 ? realloc(f->data.d, c) : NULL;
      if (!n) {
        f->state = 4;
        return;
      }
      f->data.d = n;
      f->cap = c;
    }
    memcpy(f->data.d + f->data.n, p->data, p->nbytes);
    f->data.n += p->nbytes;
    f->type = p->type;
    f->format = p->format;
  }
  __bx_prop_delete(clipwin, f->prop);
}

/* waits for the data, serving the clients */
static fetch *fetch_now(int sel, uint32_t target) {
  static int busy;
  fetch *f = &fetches[1];
  if (busy)
    return NULL;
  busy = 1;
  fetch_start(f, sel, target);
  while (f->state == 1 || f->state == 2) {
    __bx_flush_all();
    WaitForSingleObject(__bx_wake, 10);
    __bx_serve();
    fetch_poll(f);
  }
  busy = 0;
  return f->state == 3 ? f : NULL;
}

/* ---- taking the Windows clipboard ---- */

static int we_own;      /* its contents are an X owner's */
static int asserting;   /* emptying it ourselves */

enum { K_TEXT, K_HTML, K_FILES, K_PNG, K_BMP, NKINDS };
static struct {
  int active;            /* 1: asking what there is; 2: fetching; 0: idle */
  int sel, kind, retried, secret;
  uint32_t target[NKINDS];   /* what to ask for; 0: not offered */
  blob got[NKINDS];
  uint8_t have[NKINDS], latin1;
} job;
static uint32_t promised[NKINDS];   /* what is on the clipboard unrendered */
static int promised_sel;
static struct {          /* a client waiting for SAVE_TARGETS */
  bx_client *client;
  uint32_t window, prop, time;
  int kind;
} save;

static void job_drop(void) {
  for (int i = 0; i < NKINDS; i++)
    free(job.got[i].d);
  memset(&job, 0, sizeof job);
  if (fetches[0].state)
    fetch_reset(&fetches[0]);
}

static void put_format(UINT fmt, HGLOBAL g) {
  if (g && !SetClipboardData(fmt, g))
    GlobalFree(g);
}

/* promised image formats, rendered from what the owner sends; the clipboard is open */
static int render_image(uint32_t target, const blob *b, UINT fmt) {
  HGLOBAL g = NULL;
  int png = target == CA(PNG);
  if (fmt == 0 || fmt == CF_DIBV5_ || fmt == CF_DIB_) {
    g = png ? w_dib_from_png(b) : w_dib_from_bmp(b);
    if (!g)
      return 0;
    put_format(png ? CF_DIBV5_ : CF_DIB_, g);
  }
  if (png && (fmt == 0 || fmt == cf_png))
    put_format(cf_png, global_of(b->d, b->n));
  return 1;
}

/* the job is done: everything goes on the Windows clipboard */
static void publish(void) {
  HWND hw = __bx_clip_hwnd();
  formats_init();
  int any = 0;
  for (int i = 0; i < NKINDS; i++)
    any |= job.have[i] || job.target[i];
  int open = 0;
  for (int i = 0; any && hw && i < 20 && !(open = OpenClipboard(hw)); i++)
    Sleep(5);   /* another program is looking */
  if (open) {
    asserting = 1;
    EmptyClipboard();
    asserting = 0;
    we_own = 1;
    memset(promised, 0, sizeof promised);
    promised_sel = job.sel;
    HGLOBAL g;
    if (job.secret)
      put_format(cf_exclude, global_of("\1\0\0", 4));
    if (job.have[K_FILES] && (g = w_files(&job.got[K_FILES])) != NULL)
      put_format(CF_HDROP_, g);
    if (job.have[K_HTML])
      put_format(cf_html, w_html(&job.got[K_HTML]));
    if (job.have[K_TEXT]) {
      put_format(CF_UNICODETEXT, w_text(&job.got[K_TEXT], job.latin1));
    } else if (job.target[K_TEXT]) {
      promised[K_TEXT] = job.target[K_TEXT];
      SetClipboardData(CF_UNICODETEXT, NULL);
    }
    if (job.target[K_PNG]) {
      promised[K_PNG] = job.target[K_PNG];
      SetClipboardData(cf_png, NULL);
      SetClipboardData(CF_DIBV5_, NULL);
    } else if (job.target[K_BMP]) {
      promised[K_BMP] = job.target[K_BMP];
      SetClipboardData(CF_DIB_, NULL);
    }
    CloseClipboard();
  }
  job_drop();
}

/* the next thing to ask for, or the end */
static void job_next(void) {
  static const uint8_t eager[] = {K_TEXT, K_HTML, K_FILES};
  while (job.kind < (int)sizeof eager) {
    int k = eager[job.kind];
    if (job.target[k] && !job.have[k]) {
      fetch_start(&fetches[0], job.sel, job.target[k]);
      return;
    }
    job.kind++;
  }
  publish();
}

static void job_start(int sel) {
  job_drop();
  job.active = 1;
  job.sel = sel;
  fetch_start(&fetches[0], sel, CA(TARGETS));
}

static void job_poll(void) {
  fetch *f = &fetches[0];
  fetch_poll(f);
  if (f->state != 3 && f->state != 4)
    return;
  if (job.active == 1) {
    int ok = 0;
    if (f->state == 3 && f->format == 32) {
      int rank = 0;
      for (size_t i = 0; i + 4 <= f->data.n; i += 4) {
        uint32_t a = bx_le32(f->data.d + i);
        int r = a == CA(UTF8) ? 4 : a == CA(PLAIN_UTF8) ? 3 : a == BX_ATOM_STRING ? 2 : a == CA(TEXT) ? 1 : 0;
        if (r > rank) {
          rank = r;
          job.target[K_TEXT] = a;
        }
        if (a == CA(HTML))
          job.target[K_HTML] = a;
        else if (a == CA(URIS))
          job.target[K_FILES] = a;
        else if (a == CA(PNG))
          job.target[K_PNG] = a;
        else if (a == CA(BMP))
          job.target[K_BMP] = a;
        else if (a == CA(SECRET))
          job.secret = 1;
        ok |= a != CA(TARGETS) && a != CA(MULTIPLE) && a != CA(TIMESTAMP);
      }
    }
    if (!ok)
      job.target[K_TEXT] = CA(UTF8);   /* an owner that knows no TARGETS: try text */
    job.active = 2;
    fetch_reset(f);
    job_next();
    return;
  }
  if (job.active == 2) {
    static const uint8_t eager[] = {K_TEXT, K_HTML, K_FILES};
    int k = eager[job.kind];
    if (f->state == 3 && f->format == 8 && f->data.n <= EAGER_LIMIT) {
      if (k == K_TEXT)
        job.latin1 = f->type == BX_ATOM_STRING;
      job.got[k] = f->data;
      job.have[k] = 1;
      f->data.d = NULL;
    } else if (k == K_TEXT && f->state == 4 && !job.retried && job.target[k] != BX_ATOM_STRING) {
      job.retried = 1;
      job.target[k] = BX_ATOM_STRING;
      fetch_reset(f);
      job_next();
      return;
    } else if (f->state == 4) {
      job.target[k] = 0;
    }
    fetch_reset(f);
    job.kind++;
    job_next();
    return;
  }
  /* SAVE_TARGETS: a promised image */
  if (save.client && f->state == 3 && f->format == 8 && OpenClipboard(__bx_clip_hwnd())) {
    if (GetClipboardOwner() == __bx_clip_hwnd())
      render_image(f->target, &f->data, 0);
    CloseClipboard();
    promised[save.kind] = 0;
  }
  fetch_reset(f);
}

static int client_known(const bx_client *c) {
  for (int i = 1; i < BX_MAX_CLIENTS; i++)
    if (c && __bx.clients[i] == c)
      return 1;
  return 0;
}

static void notify(bx_client *c, uint32_t win, uint32_t sel, uint32_t target, uint32_t prop, uint32_t time) {
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_SelectionNotify;
  bx_put32le(ev + 4, time);
  bx_put32le(ev + 8, win);
  bx_put32le(ev + 12, sel);
  bx_put32le(ev + 16, target);
  bx_put32le(ev + 20, prop);
  __bx_event(c, ev);
}

static void save_poll(void) {
  if (!save.client || job.active || fetches[0].state)
    return;
  if (!client_known(save.client)) {
    save.client = NULL;
    return;
  }
  for (int k = K_PNG; k <= K_BMP; k++)
    if (promised[k] && save.kind < k && owners[promised_sel].client) {
      save.kind = k;
      fetch_start(&fetches[0], promised_sel, promised[k]);
      return;
    }
  bx_window *w = __bx_lookup(save.window, BX_RES_WINDOW);
  if (w && save.prop)
    __bx_prop_set(w, save.prop, CA(NULL_), 32, "", 0, 1);
  notify(save.client, save.window, CA(MANAGER), CA(SAVE), save.prop, save.time);
  save.client = NULL;
}

void __bx_clip_owner_changed(uint32_t selection, bx_client *client, uint32_t win) {
  int i = sel_index(selection);
  if (i < 0)
    return;
  int had = owners[i].client != NULL;
  owners[i].client = client && client->index != 0 ? client : NULL;
  owners[i].window = win;
  if (i == 1 && !primary_bridged())
    return;
  if (owners[i].client) {
    job_start(i);
    return;
  }
  if (job.active && job.sel == i)
    job_drop();
  if (had && we_own && promised_sel == i) {
    /* the client gave the selection up: so does Windows */
    HWND hw = __bx_clip_hwnd();
    if (hw && OpenClipboard(hw)) {
      asserting = 1;
      if (GetClipboardOwner() == hw)
        EmptyClipboard();
      asserting = 0;
      CloseClipboard();
    }
    memset(promised, 0, sizeof promised);
    we_own = 0;
  }
}

/* The owner's window or connection is gone: what was fetched stays on the
 * Windows clipboard, promises that nobody can keep go. */
void __bx_clip_owner_gone(uint32_t selection) {
  int i = sel_index(selection);
  if (i < 0)
    return;
  owners[i].client = NULL;
  owners[i].window = 0;
  if (job.active && job.sel == i) {
    int any = 0;
    for (int k = 0; k < NKINDS; k++) {
      any |= job.have[k];
      if (!job.have[k])
        job.target[k] = 0;
    }
    if (any)
      publish();
    else
      job_drop();
  }
  if (!we_own || promised_sel != i)
    return;
  int broken = 0;
  for (int k = 0; k < NKINDS; k++)
    broken |= promised[k] != 0;
  memset(promised, 0, sizeof promised);
  we_own = 0;
  HWND hw = __bx_clip_hwnd();
  if (!broken || !hw || !OpenClipboard(hw))
    return;
  if (GetClipboardOwner() == hw) {
    const UINT f[] = {CF_UNICODETEXT, cf_html, CF_HDROP_, cf_exclude};
    HGLOBAL keep[4] = {0};
    for (int k = 0; k < 4; k++) {
      HANDLE g = IsClipboardFormatAvailable(f[k]) ? GetClipboardData(f[k]) : NULL;
      const void *p = g ? GlobalLock((HGLOBAL)g) : NULL;
      if (p) {
        keep[k] = global_of(p, GlobalSize((HGLOBAL)g));
        GlobalUnlock((HGLOBAL)g);
      }
    }
    asserting = 1;
    EmptyClipboard();
    asserting = 0;
    for (int k = 0; k < 4; k++)
      put_format(f[k], keep[k]);
  }
  CloseClipboard();
}

/* a promised format is wanted; the clipboard is open */
static void render(UINT fmt) {
  int sel = promised_sel;
  if (!owners[sel].client)
    return;
  if (fmt == CF_UNICODETEXT && promised[K_TEXT]) {
    fetch *f = fetch_now(sel, promised[K_TEXT]);
    if (f && f->format == 8) {
      put_format(CF_UNICODETEXT, w_text(&f->data, f->type == BX_ATOM_STRING));
      promised[K_TEXT] = 0;
    }
    fetch_reset(&fetches[1]);
  } else if (fmt == cf_png || fmt == CF_DIBV5_ || fmt == CF_DIB_) {
    uint32_t t = promised[K_PNG] ? promised[K_PNG] : promised[K_BMP];
    fetch *f = t ? fetch_now(sel, t) : NULL;
    if (f && f->format == 8)
      render_image(t, &f->data, fmt);
    fetch_reset(&fetches[1]);
  }
}

LRESULT __bx_clip_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
  case WM_TIMER:
    __bx_clip_poll();
    return 0;
  case WM_RENDERFORMAT:
    render((UINT)wp);
    return 0;
  case WM_RENDERALLFORMATS:
    /* the program ends; its clients no longer answer. What could be kept is
     * on the clipboard already. */
    return 0;
  case WM_CLIPBOARDUPDATE:
    /* new contents from a Windows program: to X clients, BX's window has
     * just become the owner */
    if (!we_own) {
      uint32_t now = __bx_time();
      for (int i = 0; i < 1 + primary_bridged(); i++) {
        uint32_t atom = i ? BX_ATOM_PRIMARY : CA(CLIPBOARD);
        if (!owners[i].client)
          __bx_xfixes_selection(atom, __bx_clip_has_windows(atom) ? BX_CLIP_WINDOW : 0, 0, now);
      }
    }
    return 0;
  case WM_DESTROYCLIPBOARD:
    if (!asserting && we_own) {
      /* a Windows program took the clipboard */
      we_own = 0;
      memset(promised, 0, sizeof promised);
      job_drop();
      if (owners[0].client)
        __bx_selection_lost(CA(CLIPBOARD));
      if (primary_bridged() && owners[1].client)
        __bx_selection_lost(BX_ATOM_PRIMARY);
      owners[0].client = NULL;
      if (primary_bridged())
        owners[1].client = NULL;
    }
    return 0;
  default:
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

/* ---- giving data to X clients ---- */

typedef struct incr {      /* a transfer in pieces */
  struct incr *next;
  uint32_t window, prop, type;
  blob data;
  size_t at;
  int ready, ended;      /* the requestor deleted the last piece; the empty one is out */
  DWORD last;
} incr;
static incr *incrs;

/* a property of any window is gone (cheap when nothing is going on) */
void __bx_clip_prop_deleted(bx_window *w, uint32_t name) {
  for (incr *t = incrs; t; t = t->next)
    if (t->window == w->d.r.id && t->prop == name)
      t->ready = 1;
}

static void incr_poll(void) {
  for (incr **pp = &incrs; *pp;) {
    incr *t = *pp;
    bx_window *w = __bx_lookup(t->window, BX_RES_WINDOW);
    if (!w || (t->ready && t->ended) || GetTickCount() - t->last > 60000) {
      *pp = t->next;
      free(t->data.d);
      free(t);
      continue;
    }
    if (t->ready) {
      size_t n = t->data.n - t->at < INCR_CHUNK ? t->data.n - t->at : INCR_CHUNK;
      t->ready = 0;
      t->ended = n == 0;
      t->last = GetTickCount();
      __bx_prop_set(w, t->prop, t->type, 8, t->data.d + t->at, (uint32_t)n, 1);
      t->at += n;
    }
    pp = &t->next;
  }
}

/* puts the data (taken over) in the requestor's property */
static int give(bx_window *w, uint32_t prop, uint32_t type, int format, blob b) {
  if (!b.d)
    return 0;
  if (format == 8 && b.n > INCR_LIMIT) {
    incr *t = calloc(1, sizeof *t);
    if (!t) {
      free(b.d);
      return 0;
    }
    t->window = w->d.r.id;
    t->prop = prop;
    t->type = type;
    t->data = b;
    t->last = GetTickCount();
    unsigned char n[4];
    bx_put32le(n, (uint32_t)b.n);
    __bx_prop_set(w, prop, CA(INCR), 32, n, 1, 1);
    t->next = incrs;   /* only now: setting it again would not be a deletion, but be clear */
    incrs = t;
    return 1;
  }
  int r = __bx_prop_set(w, prop, type, format, b.d, (uint32_t)(b.n / (size_t)(format / 8)), 1) == 0;
  free(b.d);
  return r;
}

/* the format of the Windows clipboard's that target is made from */
static UINT source_format(uint32_t target) {
  formats_init();
  if (target == CA(UTF8) || target == CA(PLAIN_UTF8) || target == CA(PLAIN) || target == CA(TEXT) || target == BX_ATOM_STRING)
    return CF_UNICODETEXT;
  if (target == CA(HTML))
    return cf_html;
  if (target == CA(URIS) || target == CA(GNOME_FILES))
    return CF_HDROP_;
  if (target == CA(PNG))
    return IsClipboardFormatAvailable(cf_png) ? cf_png : CF_DIBV5_;
  if (target == CA(BMP))
    return CF_DIB_;
  return 0;
}

static blob from_windows(uint32_t target, UINT fmt, const void *p, size_t n, uint32_t *type) {
  blob b = {NULL, 0};
  *type = target;
  if (fmt == CF_UNICODETEXT) {
    int latin1 = target == BX_ATOM_STRING || target == CA(PLAIN);
    *type = target == CA(TEXT) ? CA(UTF8) : target;
    return x_text(p, n, latin1);
  }
  if (fmt == cf_html)
    return x_html(p, n);
  if (fmt == CF_HDROP_)
    return x_files(p, n, target == CA(GNOME_FILES));
  if (fmt == cf_png) {
    b.d = malloc(n ? n : 1);
    if (b.d) {
      memcpy(b.d, p, n);
      b.n = n;
    }
    return b;
  }
  if (target == CA(BMP))
    return x_bmp(p, n);
  if (fmt == CF_DIBV5_) {
    int w, h, alpha;
    uint32_t *px = dib_argb(p, n, &w, &h, &alpha);
    if (px)
      b.d = __bx_png_encode(px, w, h, alpha, &b.n);
    free(px);
  }
  return b;
}

static blob windows_data(uint32_t target, uint32_t *type) {
  blob b = {NULL, 0};
  UINT fmt = source_format(target);
  HWND hw = __bx_clip_hwnd();
  if (!fmt || !hw || !IsClipboardFormatAvailable(fmt) || !OpenClipboard(hw))
    return b;
  HANDLE g = GetClipboardData(fmt);
  const void *p = g ? GlobalLock((HGLOBAL)g) : NULL;
  if (p) {
    b = from_windows(target, fmt, p, GlobalSize((HGLOBAL)g), type);
    GlobalUnlock((HGLOBAL)g);
  }
  CloseClipboard();
  return b;
}

static int windows_targets(uint32_t *v) {
  int n = 0;
  const uint32_t t[] = {CA(UTF8), BX_ATOM_STRING, CA(TEXT), CA(PLAIN_UTF8), CA(PLAIN), CA(HTML), CA(URIS), CA(GNOME_FILES),
                        CA(PNG),  CA(BMP)};
  for (size_t i = 0; i < sizeof t / sizeof *t; i++)
    if (IsClipboardFormatAvailable(source_format(t[i])))
      v[n++] = t[i];
  return n;
}

/* the Windows clipboard has something for X clients */
int __bx_clip_has_windows(uint32_t selection) {
  uint32_t v[16];
  return sel_index(selection) >= 0 && !we_own && clipwin && windows_targets(v) > 0;
}

/* when the Windows clipboard's contents were set, as far as BX can tell */
static uint32_t windows_time(void) {
  static DWORD seq;
  static uint32_t when;
  DWORD s = GetClipboardSequenceNumber();
  if (s != seq || !when) {
    seq = s;
    when = __bx_time();
  }
  return when;
}

typedef struct offer {
  uint32_t target, type;
  blob data;
} offer;
static struct {
  int active;              /* 1 entered, 2 dropped */
  uint32_t top, target, proxy;
  int version;
  int waiting, moved, accepted;
  int x, y;
  uint32_t action, time;
  DWORD last;
  int noffers;
  offer offers[12];
} dnd;

/* one target into one property; 1 if it worked */
static int convert_one(bx_window *w, uint32_t selection, uint32_t target, uint32_t prop) {
  uint32_t v[20], type = 0;
  int n = 0;
  blob b = {NULL, 0};
  int drag = selection == CA(DND_SEL);
  if (target == CA(TARGETS)) {
    v[n++] = CA(TARGETS);
    v[n++] = CA(MULTIPLE);
    if (!drag)
      v[n++] = CA(TIMESTAMP);
    if (drag)
      for (int i = 0; i < dnd.noffers; i++)
        v[n++] = dnd.offers[i].target;
    else
      n += windows_targets(v + n);
    return __bx_prop_set(w, prop, BX_ATOM_ATOM, 32, v, (uint32_t)n, 1) == 0;
  }
  if (target == CA(TIMESTAMP) && !drag) {
    v[0] = windows_time();
    return __bx_prop_set(w, prop, BX_ATOM_INTEGER, 32, v, 1, 1) == 0;
  }
  if (drag) {
    for (int i = 0; i < dnd.noffers; i++)
      if (dnd.offers[i].target == target) {
        type = dnd.offers[i].type;
        b.n = dnd.offers[i].data.n;
        b.d = malloc(b.n + 1);
        if (b.d)
          memcpy(b.d, dnd.offers[i].data.d, b.n);
      }
  } else {
    b = windows_data(target, &type);
  }
  return give(w, prop, type, 8, b);
}

/* a ConvertSelection that no client answers; 0: refuse it */
int __bx_clip_convert(bx_client *c, uint32_t selection, uint32_t target, uint32_t property, uint32_t win, uint32_t time) {
  bx_window *w = __bx_lookup(win, BX_RES_WINDOW);
  if (!w || !clipwin)
    return 0;
  if (selection == CA(MANAGER)) {
    if (target == CA(TARGETS)) {
      uint32_t v[2] = {CA(TARGETS), CA(SAVE)};
      uint32_t p = property ? property : target;
      __bx_prop_set(w, p, BX_ATOM_ATOM, 32, v, 2, 1);
      notify(c, win, selection, target, p, time);
      return 1;
    }
    if (target != CA(SAVE) || save.client || !owners[0].client)
      return 0;
    save.client = c;
    save.window = win;
    save.prop = property;
    save.time = time;
    save.kind = 0;
    return 1;   /* save_poll answers */
  }
  if (selection == CA(DND_SEL) ? !dnd.active : (sel_index(selection) < 0 || we_own))
    return 0;
  int ok = 0;
  if (target == CA(MULTIPLE)) {
    bx_prop *p = property ? __bx_prop_find(w, property) : NULL;
    if (p && p->format == 32 && p->nbytes >= 8) {
      uint32_t n = p->nbytes / 8;
      uint32_t *v = malloc((size_t)n * 8);
      if (v) {
        memcpy(v, p->data, (size_t)n * 8);
        for (uint32_t i = 0; i < n; i++)
          if (v[2 * i] == CA(MULTIPLE) || !__bx_atom_valid(v[2 * i + 1]) ||
              !convert_one(w, selection, v[2 * i], v[2 * i + 1]))
            v[2 * i + 1] = 0;
        __bx_prop_set(w, property, CA(ATOM_PAIR), 32, v, n * 2, 1);
        free(v);
        ok = 1;
      }
    }
  } else {
    if (!property)
      property = target;   /* obsolete clients */
    ok = convert_one(w, selection, target, property);
  }
  notify(c, win, selection, target, ok ? property : 0, time);
  return 1;
}

/* ---- drag and drop ---- */

typedef struct ole_format {
  uint16_t cf;
  void *device;
  DWORD aspect;
  LONG index;
  DWORD tymed;
} ole_format;
typedef struct ole_medium {
  DWORD tymed;
  HGLOBAL global;
  void *release;
} ole_medium;
typedef struct data_object data_object;
struct data_object {
  struct {
    HRESULT (*query)(data_object *, const void *, void **);
    ULONG (*addref)(data_object *);
    ULONG (*release)(data_object *);
    HRESULT (*get)(data_object *, ole_format *, ole_medium *);
  } const *v;
};
typedef struct drop_target {
  const struct drop_vtbl *v;
  LONG refs;
  HWND hwnd;
} drop_target;
struct drop_vtbl {
  HRESULT (*query)(drop_target *, const void *, void **);
  ULONG (*addref)(drop_target *);
  ULONG (*release)(drop_target *);
  HRESULT (*enter)(drop_target *, data_object *, DWORD keys, POINT at, DWORD *effect);
  HRESULT (*over)(drop_target *, DWORD keys, POINT at, DWORD *effect);
  HRESULT (*leave)(drop_target *);
  HRESULT (*drop)(drop_target *, data_object *, DWORD keys, POINT at, DWORD *effect);
};

static struct {
  int state;   /* 0 not tried, 1 there, -1 not */
  HRESULT (*init)(void *);
  HRESULT (*reg)(HWND, void *);
  HRESULT (*revoke)(HWND);
  void (*free_medium)(ole_medium *);
} ole;

static void dnd_message(uint32_t type, uint32_t d1, uint32_t d2, uint32_t d3, uint32_t d4) {
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_ClientMessage | 0x80;
  ev[1] = 32;
  bx_put32le(ev + 4, dnd.target);
  bx_put32le(ev + 8, type);
  bx_put32le(ev + 12, CLIP_WIN_ID);
  bx_put32le(ev + 16, d1);
  bx_put32le(ev + 20, d2);
  bx_put32le(ev + 24, d3);
  bx_put32le(ev + 28, d4);
  bx_window *w = __bx_lookup(dnd.proxy ? dnd.proxy : dnd.target, BX_RES_WINDOW);
  if (w && w->d.r.owner)
    __bx_event(w->d.r.owner, ev);
}

static void dnd_end(void) {
  for (int i = 0; i < dnd.noffers; i++)
    free(dnd.offers[i].data.d);
  memset(&dnd, 0, sizeof dnd);
}

static void dnd_offer(data_object *o, UINT cf, const uint32_t *targets, int n) {
  ole_format f = {(uint16_t)cf, NULL, 1, -1, 1};   /* content, HGLOBAL */
  ole_medium m = {0, NULL, NULL};
  if (o->v->get(o, &f, &m) != 0)
    return;
  const void *p = m.tymed == 1 && m.global ? GlobalLock(m.global) : NULL;
  if (p) {
    size_t sz = GlobalSize(m.global);
    for (int i = 0; i < n && dnd.noffers < 12; i++) {
      offer *t = &dnd.offers[dnd.noffers];
      t->data = from_windows(targets[i], cf, p, sz, &t->type);
      if (t->data.d) {
        t->target = targets[i];
        dnd.noffers++;
      }
    }
    GlobalUnlock(m.global);
  }
  ole.free_medium(&m);
}

/* the window under the pointer that takes drops */
static bx_window *dnd_find(bx_window *w, int x, int y, int *version, uint32_t *proxy) {
  while (w) {
    bx_prop *p = __bx_prop_find(w, CA(PROXY));
    bx_window *q = p && p->format == 32 && p->nbytes >= 4 ? __bx_lookup(bx_le32(p->data), BX_RES_WINDOW) : NULL;
    p = __bx_prop_find(q ? q : w, CA(AWARE));
    if (p && p->format == 32 && p->nbytes >= 4) {
      *version = (int)bx_le32(p->data);
      *proxy = q ? q->d.r.id : 0;
      return w;
    }
    bx_window *k = w->last;
    x -= w->x + w->bw;
    y -= w->y + w->bw;
    while (k && !(k->mapped && k->cls == 1 && x >= k->x && y >= k->y && x < k->x + k->d.width + 2 * k->bw &&
                  y < k->y + k->d.height + 2 * k->bw))
      k = k->prev;
    w = k;
  }
  return NULL;
}

static void dnd_position(void) {
  dnd.moved = 0;
  dnd.waiting = 1;
  dnd.last = GetTickCount();
  dnd_message(CA(POSITION), 0, (uint32_t)dnd.x << 16 | (uint32_t)(dnd.y & 0xffff), __bx_time(), CA(COPY));
}

static void dnd_move(HWND hwnd, POINT at) {
  dnd.x = at.x - __bx.vx;
  dnd.y = at.y - __bx.vy;
  bx_host *h = (bx_host *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  int version = 0;
  uint32_t proxy = 0;
  bx_window *t = h && h->w ? dnd_find(h->w, dnd.x, dnd.y, &version, &proxy) : NULL;
  if (version < 3)
    t = NULL;
  if ((t ? t->d.r.id : 0) != dnd.target) {
    if (dnd.target)
      dnd_message(CA(LEAVE), 0, 0, 0, 0);
    dnd.target = t ? t->d.r.id : 0;
    dnd.proxy = proxy;
    dnd.waiting = dnd.accepted = 0;
    if (t) {
      uint32_t v[12];
      dnd.version = version < 5 ? version : 5;
      for (int i = 0; i < 12; i++)
        v[i] = i < dnd.noffers ? dnd.offers[i].target : 0;
      __bx_prop_set(clipwin, CA(TYPE_LIST), BX_ATOM_ATOM, 32, v, (uint32_t)dnd.noffers, 1);
      dnd_message(CA(ENTER), (uint32_t)dnd.version << 24 | (dnd.noffers > 3), v[0], v[1], v[2]);
    }
  }
  if (!t)
    return;
  if (dnd.waiting)
    dnd.moved = 1;   /* sent when the answer to the last one is here */
  else
    dnd_position();
}

static DWORD dnd_effect(DWORD allowed) {
  if (!dnd.target || !dnd.accepted)
    return 0;
  return allowed & 1 ? 1 : allowed & 4 ? 4 : 0;   /* a copy, or else a link; never a move */
}

/* XdndStatus and XdndFinished */
void __bx_clip_client_message(const unsigned char *ev) {
  uint32_t type = bx_le32(ev + 8);
  if (!dnd.active || bx_le32(ev + 12) != dnd.target)
    return;
  if (type == CA(STATUS)) {
    dnd.waiting = 0;
    dnd.last = GetTickCount();
    dnd.accepted = (int)(bx_le32(ev + 16) & 1);
    dnd.action = bx_le32(ev + 28);
    if (dnd.moved)
      dnd_position();
  } else if (type == CA(FINISHED) && dnd.active == 2) {
    dnd_end();
  }
}

static void dnd_poll(void) {
  if (!dnd.active)
    return;
  if (dnd.active == 2 && !dnd.waiting) {   /* dropped, and the last answer is in */
    dnd.active = 3;
    dnd.last = GetTickCount();
    if (dnd.accepted) {
      __bx_selection_own(CA(DND_SEL), CLIP_WIN_ID);
      dnd_message(CA(DROP), 0, __bx_time(), 0, 0);
      dnd.active = 2;
      dnd.waiting = -1;   /* for XdndFinished */
    } else {
      dnd_message(CA(LEAVE), 0, 0, 0, 0);
      dnd_end();
    }
  } else if (dnd.active == 2 && GetTickCount() - dnd.last > (dnd.waiting < 0 ? 60000u : 3000u)) {
    if (dnd.waiting > 0)
      dnd_message(CA(LEAVE), 0, 0, 0, 0);
    dnd_end();
  }
}

static HRESULT dt_query(drop_target *t, const void *iid, void **out) {
  /* IUnknown {00000000-...-C000000000000046}, IDropTarget {00000122-...} */
  static const unsigned char tail[12] = {0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
  uint32_t a = bx_le32(iid);
  if ((a == 0 || a == 0x122) && !memcmp((const char *)iid + 4, tail, 12)) {
    InterlockedIncrement(&t->refs);
    *out = t;
    return 0;
  }
  *out = NULL;
  return (HRESULT)0x80004002;   /* E_NOINTERFACE */
}
static ULONG dt_addref(drop_target *t) { return (ULONG)InterlockedIncrement(&t->refs); }
static ULONG dt_release(drop_target *t) {
  LONG n = InterlockedDecrement(&t->refs);
  if (!n)
    free(t);
  return (ULONG)n;
}
static HRESULT dt_enter(drop_target *t, data_object *o, DWORD keys, POINT at, DWORD *effect) {
  (void)keys;
  formats_init();
  if (dnd.active)
    dnd_end();
  dnd.active = 1;
  const uint32_t files[] = {CA(URIS)}, text[] = {CA(UTF8), CA(PLAIN_UTF8), CA(PLAIN), BX_ATOM_STRING}, html[] = {CA(HTML)};
  dnd_offer(o, CF_HDROP_, files, 1);
  dnd_offer(o, CF_UNICODETEXT, text, 4);
  dnd_offer(o, cf_html, html, 1);
  if (dnd.noffers)
    dnd_move(t->hwnd, at);
  *effect = dnd_effect(*effect);
  return 0;
}
static HRESULT dt_over(drop_target *t, DWORD keys, POINT at, DWORD *effect) {
  (void)keys;
  int x = at.x - __bx.vx, y = at.y - __bx.vy;
  if (dnd.active == 1 && dnd.noffers && (x != dnd.x || y != dnd.y || !dnd.target))
    dnd_move(t->hwnd, at);
  *effect = dnd_effect(*effect);
  return 0;
}
static HRESULT dt_leave(drop_target *t) {
  (void)t;
  if (dnd.active == 1) {
    if (dnd.target)
      dnd_message(CA(LEAVE), 0, 0, 0, 0);
    dnd_end();
  }
  return 0;
}
static HRESULT dt_drop(drop_target *t, data_object *o, DWORD keys, POINT at, DWORD *effect) {
  (void)o;
  (void)keys;
  if (dnd.active == 1 && dnd.noffers && (at.x - __bx.vx != dnd.x || at.y - __bx.vy != dnd.y))
    dnd_move(t->hwnd, at);
  *effect = dnd_effect(*effect);
  if (dnd.active == 1 && dnd.target)
    dnd.active = 2;   /* dnd_poll goes on: the data is here already */
  else
    dnd_end();
  return 0;
}
static const struct drop_vtbl dt_vtbl = {dt_query, dt_addref, dt_release, dt_enter, dt_over, dt_leave, dt_drop};

/* a top-level (or a window in it) takes drops: its HWND does too */
void __bx_clip_drop_target(bx_window *top) {
  bx_host *h = top ? top->host : NULL;
  if (!h || !h->hwnd || h->drops || ole.state < 0)
    return;
  if (!ole.state) {
    ole.state = -1;
    HMODULE m = LoadLibraryA("ole32.dll");
    if (!m)
      return;
    ole.init = (HRESULT(*)(void *))GetProcAddress(m, "OleInitialize");
    ole.reg = (HRESULT(*)(HWND, void *))GetProcAddress(m, "RegisterDragDrop");
    ole.revoke = (HRESULT(*)(HWND))GetProcAddress(m, "RevokeDragDrop");
    ole.free_medium = (void (*)(ole_medium *))GetProcAddress(m, "ReleaseStgMedium");
    if (!ole.init || !ole.reg || !ole.revoke || !ole.free_medium || ole.init(NULL) < 0)
      return;
    ole.state = 1;
  }
  drop_target *t = calloc(1, sizeof *t);
  if (!t)
    return;
  t->v = &dt_vtbl;
  t->refs = 1;
  t->hwnd = h->hwnd;
  if (ole.reg(h->hwnd, t) == 0)
    h->drops = 1;
  dt_release(t);
}

void __bx_clip_drop_revoke(HWND hwnd) {
  if (ole.state == 1)
    ole.revoke(hwnd);
}

static int aware_in(bx_window *w, int depth) {
  if (__bx_prop_find(w, CA(AWARE)) || __bx_prop_find(w, CA(PROXY)))
    return 1;
  for (bx_window *k = w->first; k && depth < 8; k = k->next)
    if (aware_in(k, depth + 1))
      return 1;
  return 0;
}

/* the top-level is on the screen */
void __bx_clip_mapped(bx_window *top) {
  if (clipwin && aware_in(top, 0))
    __bx_clip_drop_target(top);
}

/* a property was set on some window */
void __bx_clip_prop_set(bx_window *w, uint32_t name) {
  if (name && (name == CA(AWARE) || name == CA(PROXY)) && w != __bx.root)
    __bx_clip_drop_target(__bx_toplevel(w));
}

/* ---- once per turn of the server's loop ---- */

void __bx_clip_poll(void) {
  static int timer;
  job_poll();
  save_poll();
  if (incrs)
    incr_poll();
  dnd_poll();
  int busy = job.active || fetches[0].state || save.client || incrs || dnd.active == 2;
  if (busy != timer) {
    timer = busy;
    if (busy)
      SetTimer(__bx_clip_hwnd(), TIMER_JOB, 100, NULL);   /* for the time limits */
    else
      KillTimer(__bx_clip_hwnd(), TIMER_JOB);
  }
}
