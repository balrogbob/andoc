/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_font.c - BX: core fonts, made from the installed Windows fonts.
 *
 * An X font is a "face": one Windows typeface at one pixel size, weight and
 * slant, seen through one of the X character sets, with every glyph
 * rasterised once by GDI (GetGlyphOutlineW, monochrome) and kept as a bitmap.
 * The metrics a client is told come from those same bitmaps, so what
 * QueryFont and QueryTextExtents say is exactly what the text requests draw.
 *
 * Names are X logical font descriptions (XLFD). The catalogue has
 *   - the classic fixed-cell fonts ("fixed", "6x13", "9x15", ...) with their
 *     exact cell sizes, ascents and descents, drawn with a Windows monospace
 *     font whose glyphs are centred in and clipped to the cell;
 *   - the Adobe families (helvetica, times, courier, ...) at the usual sizes
 *     and scalable, mapped to the Windows counterparts (Arial, ...);
 *   - every installed TrueType family, scalable, under foundry "windows".
 * A name with all 14 fields that is not in the catalogue is opened at the
 * size it asks for when its family is known. */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "bx_internal.h"

/* ---- GDI declarations ---- */

typedef struct bx_logfont {
  LONG height, width, escapement, orientation, weight;
  BYTE italic, underline, strikeout, charset, outprec, clipprec, quality, pitch;
  WCHAR face[32];
} bx_logfont;

typedef struct bx_enumlogfont {
  bx_logfont lf;
  WCHAR full[64], style[32], script[32];
} bx_enumlogfont;

typedef struct bx_textmetric {
  LONG height, ascent, descent, intlead, extlead, avgwidth, maxwidth, weight, overhang, aspx, aspy;
  WCHAR first, last, def, brk;
  BYTE italic, underlined, struckout, pitch, charset;
} bx_textmetric;

typedef struct bx_fixed16 { WORD fract; short value; } bx_fixed16;
typedef struct bx_mat2 { bx_fixed16 m11, m12, m21, m22; } bx_mat2;
typedef struct bx_glyphmetrics {
  UINT bbx, bby;
  POINT origin;
  short incx, incy;
} bx_glyphmetrics;
typedef struct bx_wcrange { WCHAR low; USHORT count; } bx_wcrange;
typedef struct bx_glyphset { DWORD size, accel, nglyphs, nranges; bx_wcrange r[1]; } bx_glyphset;
typedef int(__stdcall *bx_fontenum)(const bx_logfont *, const bx_textmetric *, DWORD, LPARAM);

HFONT CreateFontIndirectW(const bx_logfont *lf);
DWORD GetGlyphOutlineW(HDC dc, UINT ch, UINT fmt, bx_glyphmetrics *gm, DWORD n, void *buf, const bx_mat2 *m);
BOOL GetTextMetricsW(HDC dc, bx_textmetric *tm);
DWORD GetFontUnicodeRanges(HDC dc, bx_glyphset *gs);
int EnumFontFamiliesExW(HDC dc, bx_logfont *lf, bx_fontenum fn, LPARAM lp, DWORD flags);

#define GGO_BITMAP_ 1
#define TT_ONLY_PRECIS_ 7
#define NONANTIALIASED_ 3
#define TRUETYPE_FONT_ 4

static HDC fdc;   /* a memory DC of the BX thread */

static HDC font_dc(void) {
  if (!fdc)
    fdc = CreateCompatibleDC(NULL);
  return fdc;
}

/* ---- character sets ---- */

enum { ENC_UNICODE = 0, ENC_LATIN1 = 1 };   /* > 1: a Windows code page */

static int enc_parse(const char *reg, const char *enc) {
  if (!strcmp(reg, "iso10646"))
    return !strcmp(enc, "1") ? ENC_UNICODE : -1;
  if (!strcmp(reg, "iso8859")) {
    int n = atoi(enc);
    return n == 1 ? ENC_LATIN1 : n >= 2 && n <= 15 && n != 12 ? 28590 + n : -1;
  }
  if (!strcmp(reg, "koi8"))
    return !strcmp(enc, "u") ? 21866 : 20866;
  if (!strcmp(reg, "microsoft") && !strncmp(enc, "cp125", 5) && enc[5] >= '0' && enc[5] <= '8' && !enc[6])
    return 1250 + (enc[5] - '0');
  return -1;
}

/* Positions 1-31 of the classic fixed fonts: the line drawing set of
 * terminals. */
static const uint16_t dec_graphics[32] = {
    0,      0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1, 0x2424, 0x240b,
    0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c,
    0x2524, 0x2534, 0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7,
};

/* ---- faces ---- */

typedef struct bx_face {
  struct bx_face *next;
  int refs;
  WCHAR family[32];
  int px, bold, italic;
  int cw, ch, casc;          /* fixed cell: width, height, ascent; cw 0: proportional */
  int enc;
  HFONT font;
  int ascent, descent, avg;  /* avg: average advance, tenths of a pixel */
  int monospaced;
  int row1, row2;            /* first and last row (high byte) with characters */
  int measured;              /* bounds are valid */
  bx_glyph minb, maxb;
  int first, last, all_exist;
  uint16_t map[256];         /* single-byte sets: code to Unicode, 0 none */
  uint8_t have[8192];        /* Unicode characters the typeface has */
  bx_glyph *rows[256];
} bx_face;

static bx_face *faces;

static HFONT make_font(const WCHAR *family, int height, int width, int bold, int italic) {
  bx_logfont lf;
  memset(&lf, 0, sizeof lf);
  lf.height = height;
  lf.width = width;
  lf.weight = bold ? 700 : 400;
  lf.italic = (BYTE)(italic != 0);
  lf.charset = 1;   /* DEFAULT_CHARSET */
  lf.outprec = TT_ONLY_PRECIS_;
  lf.quality = NONANTIALIASED_;
  for (int i = 0; i < 31 && family[i]; i++)
    lf.face[i] = family[i];
  return CreateFontIndirectW(&lf);
}

static const bx_mat2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};

/* the advance of a character in the font selected in the DC */
static int advance_of(HDC dc, unsigned uc) {
  bx_glyphmetrics gm;
  memset(&gm, 0, sizeof gm);
  if (GetGlyphOutlineW(dc, uc, 0, &gm, 0, NULL, &identity) == (DWORD)GDI_ERROR)
    return 0;
  return gm.incx;
}

static int has_uc(const bx_face *f, unsigned uc) { return uc < 0x10000 && (f->have[uc >> 3] >> (uc & 7) & 1); }

static bx_face *face_get(const WCHAR *family, int px, int bold, int italic, int cw, int ch, int casc, int enc) {
  for (bx_face *f = faces; f; f = f->next)
    if (f->px == px && f->bold == bold && f->italic == italic && f->cw == cw && f->ch == ch && f->casc == casc &&
        f->enc == enc) {
      int i = 0;
      while (i < 32 && f->family[i] == family[i] && family[i])
        i++;
      if (i == 32 || f->family[i] == family[i]) {
        f->refs++;
        return f;
      }
    }
  HDC dc = font_dc();
  if (!dc)
    return NULL;
  bx_face *f = calloc(1, sizeof *f);
  if (!f)
    return NULL;
  for (int i = 0; i < 31 && family[i]; i++)
    f->family[i] = family[i];
  f->refs = 1;
  f->px = px;
  f->bold = bold;
  f->italic = italic;
  f->cw = cw;
  f->ch = ch;
  f->casc = casc;
  f->enc = enc;
  int em = px;
  if (cw) {
    /* the size whose digits fill the cell's width, but not taller than it */
    HFONT t = make_font(family, -200, 0, bold, italic);
    HGDIOBJ old = SelectObject(dc, t);
    int a = advance_of(dc, '0');
    SelectObject(dc, old);
    DeleteObject(t);
    em = a > 0 ? (cw * 200 + a * 2 / 5) / a : ch;
    if (em > ch + 1)
      em = ch + 1;
  }
  if (em < 2)
    em = 2;
  f->font = make_font(family, -em, 0, bold, italic);
  if (!f->font) {
    free(f);
    return NULL;
  }
  HGDIOBJ old = SelectObject(dc, f->font);
  bx_textmetric tm;
  memset(&tm, 0, sizeof tm);
  GetTextMetricsW(dc, &tm);
  f->ascent = cw ? casc : tm.ascent;
  f->descent = cw ? ch - casc : tm.descent;
  f->monospaced = cw || !(tm.pitch & 1);   /* TMPF_FIXED_PITCH set means variable */
  DWORD n = GetFontUnicodeRanges(dc, NULL);
  bx_glyphset *gs = n ? malloc(n) : NULL;
  if (gs && GetFontUnicodeRanges(dc, gs)) {
    for (DWORD i = 0; i < gs->nranges; i++)
      for (unsigned k = 0; k < gs->r[i].count && gs->r[i].low + k < 0x10000; k++) {
        unsigned uc = gs->r[i].low + k;
        f->have[uc >> 3] |= (uint8_t)(1u << (uc & 7));
      }
  } else {
    memset(f->have + 4, 0xff, 28);   /* Latin-1, whatever it draws */
  }
  free(gs);
  SelectObject(dc, old);
  memset(f->have, 0, 4);   /* control characters */
  f->have[0x7f >> 3] &= 0x7f;
  memset(f->have + 16, 0, 4);
  if (enc == ENC_LATIN1) {
    for (int i = 0; i < 256; i++)
      f->map[i] = (uint16_t)i;
    if (cw)
      memcpy(f->map, dec_graphics, sizeof dec_graphics);
  } else if (enc != ENC_UNICODE) {
    for (int i = 0x20; i < 256; i++) {
      char b = (char)i;
      WCHAR w[2] = {0, 0};
      if (MultiByteToWideChar((UINT)enc, 0, &b, 1, w, 2) == 1)
        f->map[i] = w[0];
    }
  }
  f->row2 = 0;
  if (enc == ENC_UNICODE)
    for (int r = 0; r < 256; r++)
      for (int i = 0; i < 32; i++)
        if (f->have[r * 32 + i])
          f->row2 = r;
  long sum = 0;
  int cnt = 0;
  for (int i = 0x20; i < 256; i++) {
    const bx_glyph *g = __bx_face_glyph(f, (unsigned)i);
    if (g) {
      sum += g->width;
      cnt++;
    }
  }
  f->avg = cnt ? (int)((sum * 10 + cnt / 2) / cnt) : 0;
  f->next = faces;
  faces = f;
  return f;
}

static void face_unref(bx_face *f) {
  if (!f || --f->refs > 0)
    return;
  /* keep a few unused faces: clients open and close the same fonts */
  int idle = 0;
  for (bx_face **pp = &faces; *pp;) {
    bx_face *g = *pp;
    if (g->refs > 0 || ++idle <= 8) {
      pp = &g->next;
      continue;
    }
    *pp = g->next;
    for (int r = 0; r < 256; r++) {
      if (g->rows[r])
        for (int i = 0; i < 256; i++)
          free(g->rows[r][i].bits);
      free(g->rows[r]);
    }
    DeleteObject(g->font);
    free(g);
  }
}

/* ---- glyphs ---- */

static void set_bit(bx_glyph *g, int x, int y) {
  if (x >= 0 && y >= 0 && x < g->rsb - g->lsb && y < g->ascent + g->descent)
    g->bits[y * g->stride + (x >> 3)] |= (uint8_t)(0x80 >> (x & 7));
}

static int glyph_box(bx_glyph *g, int lsb, int rsb, int asc, int desc) {
  g->lsb = (int16_t)lsb;
  g->rsb = (int16_t)rsb;
  g->ascent = (int16_t)asc;
  g->descent = (int16_t)desc;
  g->stride = (rsb - lsb + 7) / 8;
  size_t n = (size_t)g->stride * (size_t)(asc + desc);
  g->bits = n ? calloc(n, 1) : NULL;
  return !n || g->bits;
}

/* The box drawing characters of the cell fonts are made here so that they
 * join from cell to cell whatever the typeface. 1 left, 2 right, 4 up, 8 down. */
static int line_glyph(const bx_face *f, unsigned uc, bx_glyph *g) {
  int arms = 0, row = -1, w = f->cw, h = f->ch;
  switch (uc) {
  case 0x2500: arms = 1 | 2; break;
  case 0x2502: arms = 4 | 8; break;
  case 0x250c: arms = 2 | 8; break;
  case 0x2510: arms = 1 | 8; break;
  case 0x2514: arms = 2 | 4; break;
  case 0x2518: arms = 1 | 4; break;
  case 0x251c: arms = 2 | 4 | 8; break;
  case 0x2524: arms = 1 | 4 | 8; break;
  case 0x252c: arms = 1 | 2 | 8; break;
  case 0x2534: arms = 1 | 2 | 4; break;
  case 0x253c: arms = 15; break;
  case 0x23ba: row = 0; break;
  case 0x23bb: row = h / 4; break;
  case 0x23bc: row = h * 3 / 4; break;
  case 0x23bd: row = h - 1; break;
  default: return 0;
  }
  if (!glyph_box(g, 0, w, f->casc, h - f->casc))
    return 0;
  g->width = (int16_t)w;
  int cx = w / 2, cy = h / 2;
  if (row >= 0)
    for (int x = 0; x < w; x++)
      set_bit(g, x, row);
  for (int x = 0; x < w; x++)
    if ((x <= cx && (arms & 1)) || (x >= cx && (arms & 2)))
      set_bit(g, x, cy);
  for (int y = 0; y < h; y++)
    if ((y <= cy && (arms & 4)) || (y >= cy && (arms & 8)))
      set_bit(g, cx, y);
  return 1;
}

static void load_glyph(bx_face *f, unsigned code, bx_glyph *g) {
  g->loaded = 1;
  unsigned uc = f->enc == ENC_UNICODE ? code : code < 256 ? f->map[code] : 0;
  if (code == 0) {
    /* the default character: an empty box */
    int w = f->cw ? f->cw : f->px / 2 + 2, a = f->ascent * 3 / 4;
    if (w < 3)
      w = 3;
    if (a < 3)
      a = 3;
    if (!glyph_box(g, 0, w - 1, a, 0))
      return;
    for (int x = 0; x < w - 1; x++) {
      set_bit(g, x, 0);
      set_bit(g, x, a - 1);
    }
    for (int y = 0; y < a; y++) {
      set_bit(g, 0, y);
      set_bit(g, w - 2, y);
    }
    g->width = (int16_t)w;
    g->exists = 1;
    return;
  }
  if (!uc)
    return;
  if (f->cw && line_glyph(f, uc, g)) {
    g->exists = 1;
    return;
  }
  if (!has_uc(f, uc))
    return;
  HDC dc = font_dc();
  HGDIOBJ old = SelectObject(dc, f->font);
  bx_glyphmetrics gm;
  memset(&gm, 0, sizeof gm);
  DWORD n = GetGlyphOutlineW(dc, uc, GGO_BITMAP_, &gm, 0, NULL, &identity);
  uint8_t *buf = NULL;
  if (n != (DWORD)GDI_ERROR && n > 0) {
    buf = calloc(n, 1);
    if (!buf || GetGlyphOutlineW(dc, uc, GGO_BITMAP_, &gm, n, buf, &identity) == (DWORD)GDI_ERROR)
      n = (DWORD)GDI_ERROR;
  }
  SelectObject(dc, old);
  if (n == (DWORD)GDI_ERROR) {
    free(buf);
    return;
  }
  g->exists = 1;
  g->width = (int16_t)(f->cw ? f->cw : gm.incx);
  if (n == 0)
    return;   /* a space */
  int ox = gm.origin.x, oy = gm.origin.y;   /* ink box: left, top above the baseline */
  int bw = (int)gm.bbx, bh = (int)gm.bby, ss = (bw + 31) / 32 * 4;
  if ((size_t)ss * bh > n)
    bh = (int)(n / (DWORD)ss);
  if (f->cw)
    ox += (f->cw - gm.incx) / 2;
  /* the ink really set, inside the cell for the cell fonts */
  int x1 = 1 << 20, x2 = -1, y1 = 1 << 20, y2 = -1;
  for (int y = 0; y < bh; y++)
    for (int x = 0; x < bw; x++) {
      if (!(buf[y * ss + (x >> 3)] & (0x80 >> (x & 7))))
        continue;
      if (f->cw && (ox + x < 0 || ox + x >= f->cw || oy - y > f->ascent || oy - y <= -f->descent))
        continue;
      if (x < x1)
        x1 = x;
      if (x > x2)
        x2 = x;
      if (y < y1)
        y1 = y;
      if (y > y2)
        y2 = y;
    }
  if (x2 >= x1 && glyph_box(g, ox + x1, ox + x2 + 1, oy - y1, y2 + 1 - oy)) {
    for (int y = y1; y <= y2; y++)
      for (int x = x1; x <= x2; x++)
        if (buf[y * ss + (x >> 3)] & (0x80 >> (x & 7)))
          set_bit(g, x - x1, y - y1);
  } else if (x2 >= x1) {
    g->lsb = g->rsb = g->ascent = g->descent = 0;
  }
  free(buf);
}

const bx_glyph *__bx_face_glyph(bx_face *f, unsigned code) {
  if (code > 0xffff || (f->enc != ENC_UNICODE && code > 0xff))
    return NULL;
  bx_glyph **row = &f->rows[code >> 8];
  if (!*row) {
    *row = calloc(256, sizeof(bx_glyph));
    if (!*row)
      return NULL;
  }
  bx_glyph *g = &(*row)[code & 0xff];
  if (!g->loaded)
    load_glyph(f, code, g);
  return g->exists ? g : NULL;
}

const bx_glyph *__bx_font_glyph(bx_font *f, unsigned code) {
  if (!f || !f->face)
    return NULL;
  const bx_glyph *g = __bx_face_glyph(f->face, code);
  return g ? g : __bx_face_glyph(f->face, 0);
}

static void widen(bx_glyph *lo, bx_glyph *hi, const bx_glyph *g, int first) {
#define FIELD(x)                    \
  do {                              \
    if (first || g->x < lo->x)      \
      lo->x = g->x;                 \
    if (first || g->x > hi->x)      \
      hi->x = g->x;                 \
  } while (0)
  FIELD(lsb);
  FIELD(rsb);
  FIELD(width);
  FIELD(ascent);
  FIELD(descent);
#undef FIELD
}

/* bounds over every character: rasterises the whole face once */
static void face_measure(bx_face *f) {
  if (f->measured)
    return;
  f->measured = 1;
  int first = 1;
  f->all_exist = 1;
  f->first = 255;
  f->last = 0;
  for (int r = 0; r <= f->row2; r++)
    for (int i = 0; i < 256; i++) {
      const bx_glyph *g = __bx_face_glyph(f, (unsigned)(r << 8 | i));
      if (!g) {
        f->all_exist = 0;
        continue;
      }
      widen(&f->minb, &f->maxb, g, first);
      first = 0;
      if (i < f->first)
        f->first = i;
      if (i > f->last)
        f->last = i;
    }
  if (first)
    f->first = 0;
  if (f->row2 > 0) {
    f->first = 0;
    f->last = 255;
  }
}

/* ---- the catalogue ---- */

typedef struct bx_fontent {
  char *name;          /* the full XLFD, lower case */
  WCHAR family[32];
  int px, bold, italic, cw, ch, casc, enc;
  int scalable;        /* sizes in the name are 0 */
} bx_fontent;

static bx_fontent *ents;
static int nents, entcap;

/* installed families, lower case ASCII comparison */
static WCHAR (*winfam)[32];
static uint8_t *winfam_fixed;
static int nwinfam;

static int wieq(const WCHAR *a, const char *b) {
  for (;; a++, b++) {
    int x = *a, y = (unsigned char)*b;
    if (x >= 'A' && x <= 'Z')
      x += 32;
    if (y >= 'A' && y <= 'Z')
      y += 32;
    if (x != y)
      return 0;
    if (!x)
      return 1;
  }
}

static int __stdcall enum_family(const bx_logfont *lf, const bx_textmetric *tm, DWORD type, LPARAM lp) {
  (void)lp;
  if (!(type & TRUETYPE_FONT_) || lf->face[0] == '@' || lf->charset == 2 || nwinfam >= 4096)
    return 1;
  for (int i = 0; i < 32 && lf->face[i]; i++)
    if (lf->face[i] < 0x20 || lf->face[i] > 0x7e)
      return 1;   /* X font names are Latin-1; the ASCII ones are enough */
  for (int i = nwinfam - 1; i >= 0; i--)
    if (!memcmp(winfam[i], lf->face, sizeof lf->face) || !memcmp(winfam[i], lf->face, 31 * sizeof(WCHAR)))
      return 1;
  if (nwinfam % 64 == 0) {
    void *p = realloc(winfam, (size_t)(nwinfam + 64) * sizeof *winfam);
    if (!p)
      return 0;
    winfam = p;
    void *q = realloc(winfam_fixed, (size_t)nwinfam + 64);
    if (!q)
      return 0;
    winfam_fixed = q;
  }
  memset(winfam[nwinfam], 0, sizeof *winfam);
  for (int i = 0; i < 31 && lf->face[i]; i++)
    winfam[nwinfam][i] = lf->face[i];
  winfam_fixed[nwinfam++] = !(tm->pitch & 1);
  return 1;
}

/* X families and their Windows counterparts, best first */
static const struct {
  const char *foundry, *family, *spacing;
  const char *win[6];
  uint8_t adobe_sizes;   /* the classic bitmap sizes are listed too */
} families[] = {
    {"misc", "fixed", "c", {"Consolas", "Lucida Console", "DejaVu Sans Mono", "Liberation Mono", "Courier New"}, 0},
    {"adobe", "helvetica", "p", {"Arial", "Liberation Sans", "Helvetica", "Tahoma", "DejaVu Sans"}, 1},
    {"adobe", "times", "p", {"Times New Roman", "Liberation Serif", "Times", "DejaVu Serif"}, 2},
    {"adobe", "courier", "m", {"Courier New", "Liberation Mono", "Courier", "DejaVu Sans Mono"}, 3},
    {"adobe", "new century schoolbook", "p",
     {"Century Schoolbook", "Georgia", "Times New Roman", "Liberation Serif", "DejaVu Serif"}, 0},
    {"b&h", "lucida", "p", {"Lucida Sans Unicode", "Lucida Sans", "Tahoma", "DejaVu Sans"}, 0},
    {"b&h", "lucidabright", "p", {"Lucida Bright", "Georgia", "Times New Roman", "DejaVu Serif"}, 0},
    {"b&h", "lucidatypewriter", "m", {"Lucida Console", "Consolas", "DejaVu Sans Mono", "Courier New"}, 0},
    {"bitstream", "charter", "p", {"Bitstream Charter", "Georgia", "Times New Roman", "DejaVu Serif"}, 0},
    {"schumacher", "clean", "m", {"Lucida Console", "Consolas", "DejaVu Sans Mono", "Courier New"}, 0},
};
#define NFAMILIES (sizeof families / sizeof families[0])

/* the installed typeface for a family row */
static void pick_family(size_t row, WCHAR out[32]) {
  memset(out, 0, 32 * sizeof(WCHAR));
  for (int k = 0; k < 6 && families[row].win[k]; k++)
    for (int i = 0; i < nwinfam; i++)
      if (wieq(winfam[i], families[row].win[k])) {
        memcpy(out, winfam[i], 32 * sizeof(WCHAR));
        return;
      }
  /* nothing installed: any fixed or proportional family, else let GDI choose */
  int fixed = families[row].spacing[0] != 'p';
  for (int i = 0; i < nwinfam; i++)
    if (winfam_fixed[i] == fixed) {
      memcpy(out, winfam[i], 32 * sizeof(WCHAR));
      return;
    }
  const char *s = families[row].win[0];
  for (int i = 0; i < 31 && s[i]; i++)
    out[i] = (WCHAR)s[i];
}

static void ent_add(const char *name, const WCHAR *family, int px, int bold, int italic, int cw, int ch, int casc,
                    int enc, int scalable) {
  if (nents == entcap) {
    int nc = entcap ? entcap * 2 : 256;
    bx_fontent *p = realloc(ents, (size_t)nc * sizeof *p);
    if (!p)
      return;
    ents = p;
    entcap = nc;
  }
  bx_fontent *e = &ents[nents];
  memset(e, 0, sizeof *e);
  e->name = strdup(name);
  if (!e->name)
    return;
  memcpy(e->family, family, 32 * sizeof(WCHAR));
  e->px = px;
  e->bold = bold;
  e->italic = italic;
  e->cw = cw;
  e->ch = ch;
  e->casc = casc;
  e->enc = enc;
  e->scalable = scalable;
  nents++;
}

/* the classic cell fonts: alias, cell, ascent and the size fields of the name */
static const struct {
  const char *alias;
  uint8_t w, h, asc, bold, oblique;
  const char *mid;    /* from the foundry to the average width */
} cells[] = {
    {"6x13", 6, 13, 11, 0, 0, "misc-fixed-medium-r-semicondensed--13-120-75-75-c-60"},
    {"5x7", 5, 7, 6, 0, 0, "misc-fixed-medium-r-normal--7-70-75-75-c-50"},
    {"5x8", 5, 8, 7, 0, 0, "misc-fixed-medium-r-normal--8-80-75-75-c-50"},
    {"6x9", 6, 9, 7, 0, 0, "misc-fixed-medium-r-normal--9-90-75-75-c-60"},
    {"6x10", 6, 10, 8, 0, 0, "misc-fixed-medium-r-normal--10-100-75-75-c-60"},
    {"6x12", 6, 12, 10, 0, 0, "misc-fixed-medium-r-semicondensed--12-110-75-75-c-60"},
    {"7x13", 7, 13, 11, 0, 0, "misc-fixed-medium-r-normal--13-120-75-75-c-70"},
    {"7x14", 7, 14, 12, 0, 0, "misc-fixed-medium-r-normal--14-130-75-75-c-70"},
    {"8x13", 8, 13, 11, 0, 0, "misc-fixed-medium-r-normal--13-120-75-75-c-80"},
    {"8x16", 8, 16, 12, 0, 0, "sony-fixed-medium-r-normal--16-120-100-100-c-80"},
    {"9x15", 9, 15, 12, 0, 0, "misc-fixed-medium-r-normal--15-140-75-75-c-90"},
    {"9x18", 9, 18, 14, 0, 0, "misc-fixed-medium-r-normal--18-120-100-100-c-90"},
    {"10x20", 10, 20, 16, 0, 0, "misc-fixed-medium-r-normal--20-200-75-75-c-100"},
    {"12x24", 12, 24, 22, 0, 0, "sony-fixed-medium-r-normal--24-170-100-100-c-120"},
    {"6x13bold", 6, 13, 11, 1, 0, "misc-fixed-bold-r-semicondensed--13-120-75-75-c-60"},
    {"7x13bold", 7, 13, 11, 1, 0, "misc-fixed-bold-r-normal--13-120-75-75-c-70"},
    {"7x14bold", 7, 14, 12, 1, 0, "misc-fixed-bold-r-normal--14-130-75-75-c-70"},
    {"8x13bold", 8, 13, 11, 1, 0, "misc-fixed-bold-r-normal--13-120-75-75-c-80"},
    {"9x15bold", 9, 15, 12, 1, 0, "misc-fixed-bold-r-normal--15-140-75-75-c-90"},
    {"9x18bold", 9, 18, 14, 1, 0, "misc-fixed-bold-r-normal--18-120-100-100-c-90"},
    {"6x13o", 6, 13, 11, 0, 1, "misc-fixed-medium-o-semicondensed--13-120-75-75-c-60"},
    {"7x13o", 7, 13, 11, 0, 1, "misc-fixed-medium-o-normal--13-120-75-75-c-70"},
    {"8x13o", 8, 13, 11, 0, 1, "misc-fixed-medium-o-normal--13-120-75-75-c-80"},
};
#define NCELLS (sizeof cells / sizeof cells[0])

static const struct {
  const char *alias, *pattern;
} aliases[] = {
    {"fixed", "-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1"},
    {"variable", "-*-helvetica-bold-r-normal-*-*-120-*-*-*-*-iso8859-1"},
};
#define NALIASES (sizeof aliases / sizeof aliases[0])

static void catalogue(void) {
  static int done;
  if (done)
    return;
  done = 1;
  HDC dc = font_dc();
  if (dc) {
    bx_logfont lf;
    memset(&lf, 0, sizeof lf);
    lf.charset = 1;
    EnumFontFamiliesExW(dc, &lf, enum_family, 0, 0);
  }
  static const char *const encs[2] = {"iso8859-1", "iso10646-1"};
  static const int encv[2] = {ENC_LATIN1, ENC_UNICODE};
  char nm[256];
  WCHAR wf[32];
  pick_family(0, wf);
  for (int e = 0; e < 2; e++)
    for (size_t i = 0; i < NCELLS; i++) {
      snprintf(nm, sizeof nm, "-%s-%s", cells[i].mid, encs[e]);
      ent_add(nm, wf, cells[i].h, cells[i].bold, cells[i].oblique, cells[i].w, cells[i].h, cells[i].asc, encv[e], 0);
    }
  /* the 75 dpi bitmap sizes of the Adobe families with the average widths
   * their names always had: medium-r, medium-o/i, bold-r, bold-o/i */
  static const uint8_t px[6] = {8, 10, 12, 14, 18, 24};
  static const uint8_t avg[3][4][6] = {
      {{46, 56, 67, 77, 98, 130}, {47, 57, 67, 78, 98, 130}, {50, 60, 70, 82, 103, 138}, {50, 60, 69, 82, 104, 138}},
      {{44, 54, 64, 74, 94, 124}, {42, 52, 63, 73, 94, 125}, {47, 57, 67, 77, 99, 132}, {47, 57, 68, 77, 98, 128}},
      {{50, 60, 70, 90, 110, 150}, {50, 60, 70, 90, 110, 150}, {50, 60, 70, 90, 110, 150}, {50, 60, 70, 90, 110, 150}},
  };
  for (int scal = 0; scal < 2; scal++)
    for (size_t k = 0; k < NFAMILIES; k++) {
      if (!scal && !families[k].adobe_sizes)
        continue;
      pick_family(k, wf);
      for (int st = 0; st < 4; st++) {
        const char *slant = !(st & 1) ? "r" : !strcmp(families[k].family, "times") ||
                                                  !strncmp(families[k].family, "new", 3) ? "i" : "o";
        for (int s = 0; s < (scal ? 1 : 6); s++)
          for (int e = 0; e < 2; e++) {
            char size[40];
            if (scal)
              snprintf(size, sizeof size, "0-0-0-0-%s-0", families[k].spacing);
            else
              snprintf(size, sizeof size, "%d-%d-75-75-%s-%d", px[s], px[s] * 10, families[k].spacing,
                       avg[families[k].adobe_sizes - 1][st][s]);
            snprintf(nm, sizeof nm, "-%s-%s-%s-%s-normal--%s-%s", families[k].foundry, families[k].family,
                     st & 2 ? "bold" : "medium", slant, size, encs[e]);
            ent_add(nm, wf, scal ? 0 : px[s], st >> 1, st & 1, 0, 0, 0, encv[e], scal);
          }
      }
    }
  for (int i = 0; i < nwinfam; i++) {
    char fam[32];
    int n = 0;
    for (; winfam[i][n]; n++) {
      int c = winfam[i][n];
      fam[n] = (char)(c == '-' || c == '*' || c == '?' || c == ',' || c == '"' ? ' ' : c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    fam[n] = 0;
    for (int st = 0; st < 4; st++)
      for (int e = 0; e < 2; e++) {
        snprintf(nm, sizeof nm, "-windows-%s-%s-%s-normal--0-0-0-0-%s-0-%s", fam, st & 2 ? "bold" : "medium",
                 st & 1 ? "i" : "r", winfam_fixed[i] ? "m" : "p", encs[e]);
        ent_add(nm, winfam[i], 0, st >> 1, st & 1, 0, 0, 0, encv[e], 1);
      }
  }
}

/* ---- names ---- */

/* '*' and '?' wildcards, case-insensitive */
static int glob(const char *pat, int pn, const char *s, int sn) {
  int pi = 0, si = 0, star = -1, mark = 0;
  while (si < sn) {
    char a = pi < pn ? pat[pi] : 0, b = s[si];
    if (a >= 'A' && a <= 'Z')
      a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z')
      b = (char)(b - 'A' + 'a');
    if (pi < pn && a == '*') {
      star = pi++;
      mark = si;
    } else if (pi < pn && (a == '?' || a == b)) {
      pi++;
      si++;
    } else if (star >= 0) {
      pi = star + 1;
      si = ++mark;
    } else {
      return 0;
    }
  }
  while (pi < pn && pat[pi] == '*')
    pi++;
  return pi == pn;
}
static int globs(const char *pat, const char *s) { return glob(pat, (int)strlen(pat), s, (int)strlen(s)); }

enum { F_FOUNDRY, F_FAMILY, F_WEIGHT, F_SLANT, F_SETWIDTH, F_STYLE, F_PIXEL, F_POINT, F_RESX, F_RESY, F_SPACING,
       F_AVG, F_REGISTRY, F_ENCODING, NFIELDS };
typedef struct xlfd {
  char f[NFIELDS][64];
} xlfd;

/* a name of exactly 14 fields (which may hold wildcards) */
static int xlfd_split(const char *s, int n, xlfd *x) {
  if (n < 1 || s[0] != '-')
    return 0;
  int k = -1, o = 0;
  for (int i = 0; i < n; i++) {
    char c = s[i];
    if (c == '-') {
      if (k >= 0)
        x->f[k][o] = 0;
      if (++k >= NFIELDS)
        return 0;
      o = 0;
      continue;
    }
    if (o >= 63)
      return 0;
    x->f[k][o++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
  }
  x->f[k][o] = 0;
  return k == NFIELDS - 1;
}

/* a size field: its number, 0 when it is empty, 0 or a wildcard, -1 when it
 * is something else (matrices are not supported) */
static int size_field(const char *s) {
  if (!*s || strchr(s, '*') || strchr(s, '?'))
    return 0;
  int v = 0;
  for (; *s; s++) {
    if (*s < '0' || *s > '9' || v > 100000)
      return -1;
    v = v * 10 + (*s - '0');
  }
  return v;
}

static int bold_name(const char *w) {
  return globs(w, "bold") || strstr(w, "bold") || !strcmp(w, "black") || !strcmp(w, "heavy");
}

/* what OpenFont makes of a name */
typedef struct fontspec {
  char name[256];
  WCHAR family[32];
  int px, bold, italic, cw, ch, casc, enc;
} fontspec;

static void spec_of_entry(const bx_fontent *e, fontspec *sp) {
  memset(sp, 0, sizeof *sp);
  snprintf(sp->name, sizeof sp->name, "%s", e->name);
  memcpy(sp->family, e->family, sizeof sp->family);
  sp->px = e->px;
  sp->bold = e->bold;
  sp->italic = e->italic;
  sp->cw = e->cw;
  sp->ch = e->ch;
  sp->casc = e->casc;
  sp->enc = e->enc;
}

/* instantiates a scalable entry at the size the name's fields ask for */
static int scale_entry(const bx_fontent *e, const xlfd *want, fontspec *sp) {
  xlfd x;
  if (!xlfd_split(e->name, (int)strlen(e->name), &x))
    return 0;
  int px = want ? size_field(want->f[F_PIXEL]) : 0, pt = want ? size_field(want->f[F_POINT]) : 0;
  int rx = want ? size_field(want->f[F_RESX]) : 0, ry = want ? size_field(want->f[F_RESY]) : 0;
  int av = want ? size_field(want->f[F_AVG]) : 0;
  if (px < 0 || pt < 0 || rx < 0 || ry < 0 || px > 2000 || pt > 20000 || ry > 2000 || rx > 2000)
    return 0;
  if (!ry)
    ry = rx ? rx : 75;
  if (!rx)
    rx = ry;
  if (!px)
    px = pt ? (pt * ry + 361) / 723 : 0;   /* 72.27 points to the inch, in tenths */
  if (!px)
    px = pt ? 1 : 12;
  if (px > 2000)
    return 0;
  if (!pt)
    pt = (px * 723 + ry / 2) / ry;
  spec_of_entry(e, sp);
  sp->px = px;
  int avg = av;
  if (!strcmp(x.f[F_SPACING], "c")) {   /* the cell font at any size */
    sp->cw = av >= 10 ? (av + 5) / 10 : (px + 1) / 2;
    if (sp->cw > 1000)
      return 0;
    sp->ch = px;
    sp->casc = px - (px * 2 + 5) / 11;
    avg = sp->cw * 10;
  }
  const char *reg = x.f[F_REGISTRY], *enc = x.f[F_ENCODING];
  if (want && !strchr(want->f[F_REGISTRY], '*') && !strchr(want->f[F_ENCODING], '*')) {
    int en = enc_parse(want->f[F_REGISTRY], want->f[F_ENCODING]);
    if (en < 0)
      return 0;
    sp->enc = en;
    reg = want->f[F_REGISTRY];
    enc = want->f[F_ENCODING];
  }
  if (!avg) {
    bx_face *f = face_get(sp->family, sp->px, sp->bold, sp->italic, sp->cw, sp->ch, sp->casc, sp->enc);
    if (f) {
      avg = f->avg;
      face_unref(f);
    }
  }
  snprintf(sp->name, sizeof sp->name, "-%s-%s-%s-%s-%s-%s-%d-%d-%d-%d-%s-%d-%s-%s", x.f[F_FOUNDRY], x.f[F_FAMILY],
           x.f[F_WEIGHT], x.f[F_SLANT], x.f[F_SETWIDTH], x.f[F_STYLE], px, pt, rx, ry, x.f[F_SPACING], avg, reg, enc);
  return 1;
}

/* a complete name against the scalable families: strict (every style field
 * matches), then by family with the nearest style */
static int resolve_fields(const xlfd *w, fontspec *sp) {
  if (!strcmp(w->f[F_FAMILY], "*") && !strcmp(w->f[F_FOUNDRY], "*") && !size_field(w->f[F_PIXEL]) &&
      !size_field(w->f[F_POINT]))
    return 0;
  for (int strict = 1; strict >= 0; strict--)
    for (int i = 0; i < nents; i++) {
      const bx_fontent *e = &ents[i];
      xlfd x;
      if (!e->scalable || !xlfd_split(e->name, (int)strlen(e->name), &x) || !globs(w->f[F_FAMILY], x.f[F_FAMILY]))
        continue;
      if (strict) {
        if (!globs(w->f[F_FOUNDRY], x.f[F_FOUNDRY]) || !globs(w->f[F_WEIGHT], x.f[F_WEIGHT]) ||
            !globs(w->f[F_SLANT], x.f[F_SLANT]))
          continue;
      } else {
        if (e->bold != (bold_name(w->f[F_WEIGHT]) && strcmp(w->f[F_WEIGHT], "*") != 0) ||
            e->italic != (w->f[F_SLANT][0] == 'i' || w->f[F_SLANT][0] == 'o'))
          continue;
      }
      /* the entries come in both character sets; others scale from either */
      int en = enc_parse(w->f[F_REGISTRY], w->f[F_ENCODING]);
      if (en < 0 && (!globs(w->f[F_REGISTRY], x.f[F_REGISTRY]) || !globs(w->f[F_ENCODING], x.f[F_ENCODING])))
        continue;
      if (scale_entry(e, w, sp))
        return 1;
    }
  return 0;
}

static int resolve(const char *name, int n, fontspec *sp) {
  catalogue();
  for (size_t i = 0; i < NALIASES; i++)
    if ((int)strlen(aliases[i].alias) == n && glob(name, n, aliases[i].alias, n)) {
      name = aliases[i].pattern;
      n = (int)strlen(name);
      break;
    }
  for (size_t i = 0; i < NCELLS; i++)
    if (glob(name, n, cells[i].alias, (int)strlen(cells[i].alias))) {
      spec_of_entry(&ents[i], sp);
      return 1;
    }
  for (int i = 0; i < nents; i++)
    if (!ents[i].scalable && glob(name, n, ents[i].name, (int)strlen(ents[i].name))) {
      spec_of_entry(&ents[i], sp);
      return 1;
    }
  xlfd w;
  if (xlfd_split(name, n, &w))
    return resolve_fields(&w, sp);
  for (int i = 0; i < nents; i++)
    if (ents[i].scalable && glob(name, n, ents[i].name, (int)strlen(ents[i].name)))
      return scale_entry(&ents[i], NULL, sp);
  return 0;
}

/* ---- fonts ---- */

static bx_font *font_new(const fontspec *sp) {
  bx_font *f = calloc(1, sizeof *f);
  if (!f)
    return NULL;
  f->r.type = BX_RES_FONT;
  f->refs = 1;
  if (!sp) {
    f->is_cursor_font = 1;
    return f;
  }
  f->name = strdup(sp->name);
  f->face = face_get(sp->family, sp->px, sp->bold, sp->italic, sp->cw, sp->ch, sp->casc, sp->enc);
  if (!f->face || !f->name) {
    __bx_font_unref(f);
    return NULL;
  }
  return f;
}

void __bx_font_unref(bx_font *f) {
  if (!f || --f->refs > 0)
    return;
  face_unref(f->face);
  free(f->name);
  free(f);
}

bx_font *__bx_font_default(void) {
  static bx_font *def;
  if (!def) {
    fontspec sp;
    if (resolve("fixed", 5, &sp))
      def = font_new(&sp);
  }
  return def;
}

/* a FONT or a GC */
static bx_font *fontable(uint32_t id) {
  bx_font *f = __bx_lookup(id, BX_RES_FONT);
  if (f)
    return f;
  bx_gc *g = __bx_lookup(id, BX_RES_GC);
  if (!g)
    return NULL;
  return g->font ? g->font : __bx_font_default();
}

void __bx_font_extents(bx_font *f, int *ascent, int *descent) {
  *ascent = f && f->face ? f->face->ascent : 0;
  *descent = f && f->face ? f->face->descent : 0;
}

int __bx_OpenFont(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t fid = R32(r, 4);
  size_t n = R16(r, 8);
  if (r->len != ((12 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  if (!__bx_id_ok(r->c, fid)) {
    *bad = fid;
    return BX_BadIDChoice;
  }
  const char *name = (const char *)r->p + 12;
  bx_font *f;
  if (n == 6 && glob(name, 6, "cursor", 6)) {
    f = font_new(NULL);
  } else {
    fontspec sp;
    if (!resolve(name, (int)n, &sp))
      return BX_BadName;
    f = font_new(&sp);
  }
  if (!f)
    return BX_BadAlloc;
  f->r.id = fid;
  f->r.owner = r->c;
  if (__bx_add(&f->r) < 0) {
    __bx_font_unref(f);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_CloseFont(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t fid = R32(r, 4);
  bx_font *f = __bx_lookup(fid, BX_RES_FONT);
  if (!f) {
    *bad = fid;
    return BX_BadFont;
  }
  __bx_remove(fid);
  f->r.owner = NULL;
  __bx_font_unref(f);
  return 0;
}

/* ---- font information ---- */

static void put_charinfo(bx_client *c, unsigned char *q, const bx_glyph *g) {
  bx_wr16(c, q, (uint16_t)g->lsb);
  bx_wr16(c, q + 2, (uint16_t)g->rsb);
  bx_wr16(c, q + 4, (uint16_t)g->width);
  bx_wr16(c, q + 6, (uint16_t)g->ascent);
  bx_wr16(c, q + 8, (uint16_t)g->descent);
  bx_wr16(c, q + 10, 0);
}

/* the 48 bytes from min-bounds to font-descent (offset 8 of the replies) */
static void put_fontinfo(bx_client *c, unsigned char *q, bx_font *f, int nprops) {
  if (!f || f->is_cursor_font) {
    static const bx_glyph lo = {.lsb = -8, .rsb = 1, .width = 3, .ascent = 1, .descent = -7};
    static const bx_glyph hi = {.lsb = 0, .rsb = 16, .width = 17, .ascent = 16, .descent = 16};
    put_charinfo(c, q, &lo);
    put_charinfo(c, q + 16, &hi);
    bx_wr16(c, q + 34, BX_CURSOR_GLYPHS - 1);
    q[43] = 1;
    bx_wr16(c, q + 44, 16);
    return;
  }
  bx_face *a = f->face;
  face_measure(a);
  put_charinfo(c, q, &a->minb);
  put_charinfo(c, q + 16, &a->maxb);
  bx_wr16(c, q + 32, (uint32_t)a->first);
  bx_wr16(c, q + 34, (uint32_t)a->last);
  bx_wr16(c, q + 36, 0);              /* the default character: an empty box */
  bx_wr16(c, q + 38, (uint32_t)nprops);
  q[40] = 0;                          /* LeftToRight */
  q[41] = 0;
  q[42] = (unsigned char)a->row2;
  q[43] = (unsigned char)a->all_exist;
  bx_wr16(c, q + 44, (uint32_t)a->ascent);
  bx_wr16(c, q + 46, (uint32_t)a->descent);
}

/* FONTPROPs of a font: name atom, value */
static int font_props(bx_font *f, uint32_t out[48]) {
  if (!f || !f->face || !f->name)
    return 0;
  xlfd x;
  if (!xlfd_split(f->name, (int)strlen(f->name), &x))
    return 0;
  int n = 0;
#define PROP(nm, v)                                       \
  do {                                                    \
    out[2 * n] = __bx_atom(nm, (int)strlen(nm), 0);       \
    out[2 * n + 1] = (uint32_t)(v);                       \
    n++;                                                  \
  } while (0)
#define SPROP(nm, s) PROP(nm, __bx_atom(s, (int)strlen(s), 0))
  SPROP("FOUNDRY", x.f[F_FOUNDRY]);
  SPROP("FAMILY_NAME", x.f[F_FAMILY]);
  SPROP("WEIGHT_NAME", x.f[F_WEIGHT]);
  SPROP("SLANT", x.f[F_SLANT]);
  SPROP("SETWIDTH_NAME", x.f[F_SETWIDTH]);
  SPROP("ADD_STYLE_NAME", x.f[F_STYLE]);
  PROP("PIXEL_SIZE", atoi(x.f[F_PIXEL]));
  PROP("POINT_SIZE", atoi(x.f[F_POINT]));
  PROP("RESOLUTION_X", atoi(x.f[F_RESX]));
  PROP("RESOLUTION_Y", atoi(x.f[F_RESY]));
  SPROP("SPACING", x.f[F_SPACING]);
  PROP("AVERAGE_WIDTH", atoi(x.f[F_AVG]));
  SPROP("CHARSET_REGISTRY", x.f[F_REGISTRY]);
  SPROP("CHARSET_ENCODING", x.f[F_ENCODING]);
  PROP("WEIGHT", f->face->bold ? 70 : 50);
  PROP("DEFAULT_CHAR", 0);
  const bx_glyph *g = __bx_face_glyph(f->face, 'x');
  if (g)
    PROP("X_HEIGHT", g->ascent);
  g = __bx_face_glyph(f->face, 'X');
  if (g)
    PROP("CAP_HEIGHT", g->ascent);
  PROP("QUAD_WIDTH", f->face->cw ? f->face->cw : f->face->px);
  PROP("UNDERLINE_POSITION", f->face->descent > 1 ? f->face->descent / 2 : 1);
  PROP("UNDERLINE_THICKNESS", (f->face->px + 10) / 20 > 1 ? (f->face->px + 10) / 20 : 1);
  SPROP("FONT", f->name);
  return n;
}

int __bx_QueryFont(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t fid = R32(r, 4);
  bx_font *f = fontable(fid);
  if (!f) {
    *bad = fid;
    return BX_BadFont;
  }
  uint32_t props[48];
  int np = font_props(f, props), nc = 0;
  bx_face *a = f->face;
  if (a) {
    face_measure(a);
    nc = (a->row2 + 1) * (a->last - a->first + 1);
  }
  unsigned char *p = __bx_reply(r->c, 28 + (size_t)np * 8 + (size_t)nc * 12);
  if (!p)
    return BX_BadAlloc;
  put_fontinfo(r->c, p + 8, f, np);
  bx_wr32(r->c, p + 56, (uint32_t)nc);
  unsigned char *q = p + 60;
  for (int i = 0; i < 2 * np; i++, q += 4)
    bx_wr32(r->c, q, props[i]);
  for (int row = 0; nc && row <= a->row2; row++)
    for (int i = a->first; i <= a->last; i++, q += 12) {
      const bx_glyph *g = __bx_face_glyph(a, (unsigned)(row << 8 | i));
      if (g)
        put_charinfo(r->c, q, g);
    }
  return 0;
}

int __bx_QueryTextExtents(bx_req *r, uint32_t *bad) {
  if (r->len < 8)
    return BX_BadLength;
  uint32_t fid = R32(r, 4);
  bx_font *f = fontable(fid);
  if (!f) {
    *bad = fid;
    return BX_BadFont;
  }
  size_t n = (r->len - 8) / 2;
  if (R8(r, 1) && n)
    n--;
  long x = 0, asc = 0, desc = 0, left = 0, right = 0;
  int first = 1;
  for (size_t i = 0; i < n; i++) {
    const bx_glyph *g = __bx_font_glyph(f, (unsigned)r->p[8 + 2 * i] << 8 | r->p[9 + 2 * i]);
    if (!g)
      continue;
    if (first || g->ascent > asc)
      asc = g->ascent;
    if (first || g->descent > desc)
      desc = g->descent;
    if (first || x + g->lsb < left)
      left = x + g->lsb;
    if (first || x + g->rsb > right)
      right = x + g->rsb;
    x += g->width;
    first = 0;
  }
  int fa, fd;
  __bx_font_extents(f, &fa, &fd);
  if (f->is_cursor_font) {
    fa = 16;
    asc = 16;
    x = right = (long)(17 * n);
  }
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)fa);
    bx_wr16(r->c, p + 10, (uint32_t)fd);
    bx_wr16(r->c, p + 12, (uint32_t)asc);
    bx_wr16(r->c, p + 14, (uint32_t)desc);
    bx_wr32(r->c, p + 16, (uint32_t)x);
    bx_wr32(r->c, p + 20, (uint32_t)left);
    bx_wr32(r->c, p + 24, (uint32_t)right);
  }
  return 0;
}

/* ---- listing ---- */

/* calls fn for each name matching the pattern, at most max */
typedef void (*name_fn)(void *ctx, const char *name);
static void list_names(const char *pat, int pn, int max, name_fn fn, void *ctx) {
  catalogue();
  int n = 0;
  if (n < max && glob(pat, pn, "cursor", 6)) {
    fn(ctx, "cursor");
    n++;
  }
  for (size_t i = 0; i < NALIASES && n < max; i++)
    if (glob(pat, pn, aliases[i].alias, (int)strlen(aliases[i].alias))) {
      fn(ctx, aliases[i].alias);
      n++;
    }
  for (size_t i = 0; i < NCELLS && n < max; i++)
    if (glob(pat, pn, cells[i].alias, (int)strlen(cells[i].alias))) {
      fn(ctx, cells[i].alias);
      n++;
    }
  for (int i = 0; i < nents && n < max; i++)
    if (glob(pat, pn, ents[i].name, (int)strlen(ents[i].name))) {
      fn(ctx, ents[i].name);
      n++;
    }
  /* a size that is not listed but can be opened */
  xlfd w;
  if (!n && max > 0 && xlfd_split(pat, pn, &w)) {
    fontspec sp;
    if (resolve_fields(&w, &sp))
      fn(ctx, sp.name);
  }
}

typedef struct namelist {
  char *buf;
  size_t len, cap;
  int n, oom;
} namelist;

static void add_name(void *ctx, const char *name) {
  namelist *l = ctx;
  size_t k = strlen(name);
  if (l->len + k + 1 > l->cap) {
    size_t nc = l->cap ? l->cap * 2 : 4096;
    char *p = realloc(l->buf, nc);
    if (!p) {
      l->oom = 1;
      return;
    }
    l->buf = p;
    l->cap = nc;
  }
  l->buf[l->len++] = (char)k;
  memcpy(l->buf + l->len, name, k);
  l->len += k;
  l->n++;
}

static int list_request(bx_req *r, namelist *l) {
  memset(l, 0, sizeof *l);
  if (r->len < 8)
    return BX_BadLength;
  size_t n = R16(r, 6);
  if (r->len != ((8 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  list_names((const char *)r->p + 8, (int)n, R16(r, 4), add_name, l);
  if (l->oom) {
    free(l->buf);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_ListFonts(bx_req *r, uint32_t *bad) {
  (void)bad;
  namelist l;
  int err = list_request(r, &l);
  if (err)
    return err;
  unsigned char *p = __bx_reply(r->c, l.len);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)l.n);
    if (l.len)
      memcpy(p + 32, l.buf, l.len);
  }
  free(l.buf);
  return 0;
}

int __bx_ListFontsWithInfo(bx_req *r, uint32_t *bad) {
  (void)bad;
  namelist l;
  int err = list_request(r, &l);
  if (err)
    return err;
  size_t off = 0;
  for (int i = 0; i < l.n; i++) {
    int k = (unsigned char)l.buf[off];
    const char *nm = l.buf + off + 1;
    off += 1 + (size_t)k;
    bx_font *f = NULL;
    fontspec sp;
    if (!(k == 6 && !memcmp(nm, "cursor", 6))) {
      if (!resolve(nm, k, &sp) || !(f = font_new(&sp)))
        continue;
    }
    uint32_t props[48];
    int np = font_props(f, props);
    unsigned char *p = __bx_reply(r->c, 28 + (size_t)np * 8 + (size_t)k);
    if (p) {
      p[1] = (unsigned char)k;
      put_fontinfo(r->c, p + 8, f, np);
      bx_wr32(r->c, p + 56, (uint32_t)(l.n - i - 1));   /* replies still to come */
      for (int j = 0; j < 2 * np; j++)
        bx_wr32(r->c, p + 60 + 4 * j, props[j]);
      memcpy(p + 60 + 8 * np, nm, (size_t)k);
    }
    __bx_font_unref(f);
  }
  free(l.buf);
  __bx_reply(r->c, 28);   /* the last reply: name length 0 */
  return 0;
}

static char *font_path;
static size_t font_path_len;

int __bx_SetFontPath(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len < 8)
    return BX_BadLength;
  size_t n = R16(r, 4), off = 8;
  for (size_t i = 0; i < n; i++) {
    if (off >= r->len)
      return BX_BadLength;
    off += 1 + r->p[off];
  }
  if (r->len != ((off + 3) & ~(size_t)3))
    return BX_BadLength;
  char *c = malloc(off - 8 + 2);
  if (!c)
    return BX_BadAlloc;
  memcpy(c, r->p + 8, off - 8);
  free(font_path);
  font_path = n ? c : NULL;
  font_path_len = n ? off - 8 : 0;
  if (!n)
    free(c);
  return 0;
}

int __bx_GetFontPath(bx_req *r, uint32_t *bad) {
  (void)bad;
  static const char def[] = "\x09" "built-ins";
  const char *src = font_path ? font_path : def;
  size_t len = font_path ? font_path_len : sizeof def - 1;
  int n = 0;
  for (size_t o = 0; o < len; o += 1 + (unsigned char)src[o])
    n++;
  unsigned char *p = __bx_reply(r->c, len);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)n);
    memcpy(p + 32, src, len);
  }
  return 0;
}
