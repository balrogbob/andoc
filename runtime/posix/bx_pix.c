/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_pix.c - BX: the pixel engine of the RENDER extension: reading pictures
 * (repeat, transform, filters, gradients), the compositing operators, and
 * coverage masks of trapezoids. Written from the X Rendering Extension
 * protocol; the choices the protocol leaves to the server (rounding, sample
 * positions) follow what clients see from the reference server, so that
 * results agree with it to 1/255. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "bx_render.h"

#define ONE 65536
#define CHUNK 512

/* ---- 8-bit channel arithmetic, 4 channels at a time ---- */

static inline uint32_t mul1(uint32_t a, uint32_t b) {   /* a*b/255, rounded */
  uint32_t t = a * b + 0x80;
  return (t + (t >> 8)) >> 8;
}

/* a pixel with its channels in four 16-bit lanes, and back */
#define LANES 0x00ff00ff00ff00ffull
static inline uint64_t spread(uint32_t x) { return (x | (uint64_t)x << 24) & LANES; }
static inline uint32_t pack(uint64_t t) { return (uint32_t)(t | t >> 24); }

/* every channel of x times a/255 */
static inline uint32_t mul4(uint32_t x, uint32_t a) {
  uint64_t t = spread(x) * a + 0x0080008000800080ull;
  return pack((t + (t >> 8 & LANES)) >> 8 & LANES);
}

/* channel by channel */
static inline uint32_t mulc(uint32_t x, uint32_t m) {
  return mul1(x & 255, m & 255) | mul1(x >> 8 & 255, m >> 8 & 255) << 8 | mul1(x >> 16 & 255, m >> 16 & 255) << 16 |
         mul1(x >> 24, m >> 24) << 24;
}

static inline uint32_t add4(uint32_t x, uint32_t y) {   /* saturating */
  uint64_t t = spread(x) + spread(y);
  t |= 0x0100010001000100ull - (t >> 8 & LANES);
  return pack(t & LANES);
}

/* ---- operators ---- */

int __bx_op_ok(int op) {
  return (op >= 0 && op <= 13) || (op >= 0x10 && op <= 0x1b) || (op >= 0x20 && op <= 0x2b) || (op >= 0x30 && op <= 0x3e);
}

int __bx_op_zero_src_noop(int op) {
  if (op >= 0x30)
    return 1;
  switch (op & 15) {
  case 2: case 3: case 4: case 8: case 9: case 11: return 1;
  case 12: case 13: return op < 0x10;
  }
  return 0;
}

/* the Porter-Duff operators as factors: 0, 1, Ad, 1-Ad (for the source),
 * 0, 1, As, 1-As (for the destination) */
enum { F0, F1, FA, FI };
static const uint8_t pd[13][2] = {{F0, F0}, {F1, F0}, {F0, F1}, {F1, FI}, {FI, F1}, {FA, F0}, {F0, FA},
                                  {FI, F0}, {F0, FI}, {FA, FI}, {FI, FA}, {FI, FI}, {F1, F1}};

static void over_n(uint32_t *d, const uint32_t *s, int n) {
  for (int i = 0; i < n; i++) {
    uint32_t v = s[i], a = v >> 24;
    if (a == 255)
      d[i] = v;
    else if (v)
      d[i] = add4(v, mul4(d[i], 255 - a));
  }
}

static float fdiv(float a, float b, float zero) {   /* a/b clamped to 0..1; `zero` when b is 0 */
  if (b <= 0)
    return zero;
  a /= b;
  return a < 0 ? 0 : a > 1 ? 1 : a;
}

/* source and destination factors of the disjoint (0x1n) and conjoint (0x2n) operators */
static void dc_factors(int op, float sa, float da, float *fa, float *fb) {
  int k = op & 15;
  /* the two quantities each family is built from: how much of the source is
   * outside the destination, and the reverse */
  float so, dout;
  if (op < 0x20) {
    so = fdiv(1 - da, sa, 1);
    dout = fdiv(1 - sa, da, 1);
  } else {
    so = 1 - fdiv(da, sa, 1);
    dout = 1 - fdiv(sa, da, 1);
  }
  static const uint8_t f[12][2] = {{F0, F0}, {F1, F0}, {F0, F1}, {F1, FI}, {FI, F1}, {FA, F0},
                                   {F0, FA}, {FI, F0}, {F0, FI}, {FA, FI}, {FI, FA}, {FI, FI}};
  *fa = f[k][0] == F0 ? 0 : f[k][0] == F1 ? 1 : f[k][0] == FI ? so : 1 - so;
  *fb = f[k][1] == F0 ? 0 : f[k][1] == F1 ? 1 : f[k][1] == FI ? dout : 1 - dout;
}

static float minf(float a, float b) { return a < b ? a : b; }
static float maxf(float a, float b) { return a > b ? a : b; }

/* the separable blend modes: B(cs, cd) with premultiplied operands */
static float blend1(int op, float s, float sa, float d, float da) {
  switch (op) {
  case 0x30: return s * d;
  case 0x31: return s * da + d * sa - s * d;
  case 0x32: return 2 * d < da ? 2 * s * d : sa * da - 2 * (da - d) * (sa - s);
  case 0x33: return minf(s * da, d * sa);
  case 0x34: return maxf(s * da, d * sa);
  case 0x35:   /* ColorDodge */
    if (d <= 0)
      return 0;
    if (d * sa >= sa * da - s * da || sa - s <= 0)
      return sa * da;
    return sa * sa * d / (sa - s);
  case 0x36:   /* ColorBurn */
    if (d >= da)
      return sa * da;
    if (sa * (da - d) >= s * da || s <= 0)
      return 0;
    return sa * (da - sa * (da - d) / s);
  case 0x37: return 2 * s < sa ? 2 * s * d : sa * da - 2 * (da - d) * (sa - s);
  case 0x38: {   /* SoftLight */
    if (da <= 0)
      return d * sa;
    if (2 * s <= sa)
      return d * sa - d * (da - d) * (sa - 2 * s) / da;
    if (4 * d <= da)
      return d * sa + (2 * s - sa) * d * ((16 * d / da - 12) * d / da + 3);
    return d * sa + (sqrtf(d * da) - d) * (2 * s - sa);
  }
  case 0x39: return fabsf(d * sa - s * da);
  case 0x3a: return s * da + d * sa - 2 * d * s;
  }
  return 0;
}

static float lum(const float *c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }
static float sat(const float *c) { return maxf(c[0], maxf(c[1], c[2])) - minf(c[0], minf(c[1], c[2])); }

/* gives c the luminosity l, keeping it within 0..a */
static void set_lum(float *c, float a, float l) {
  float k = l - lum(c);
  for (int i = 0; i < 3; i++)
    c[i] += k;
  l = lum(c);
  float lo = minf(c[0], minf(c[1], c[2])), hi = maxf(c[0], maxf(c[1], c[2]));
  if (lo < 0 && l - lo > 1e-6f)
    for (int i = 0; i < 3; i++)
      c[i] = l + (c[i] - l) * l / (l - lo);
  if (hi > a && hi - l > 1e-6f)
    for (int i = 0; i < 3; i++)
      c[i] = l + (c[i] - l) * (a - l) / (hi - l);
}

static void set_sat(float *c, float s) {
  float lo = minf(c[0], minf(c[1], c[2])), hi = maxf(c[0], maxf(c[1], c[2]));
  for (int i = 0; i < 3; i++)
    c[i] = hi > lo ? (c[i] - lo) * s / (hi - lo) : 0;
}

static void blend_hsl(int op, const float *s, float sa, const float *d, float da, float *out) {
  float a = sa * da, x[3], y[3];
  for (int i = 0; i < 3; i++) {
    x[i] = s[i] * da;   /* both scaled by the product of the alphas */
    y[i] = d[i] * sa;
  }
  const float *hue = op == 0x3b || op == 0x3d ? x : y, *l = op == 0x3e ? x : y;
  if (op == 0x3e)
    hue = y;
  for (int i = 0; i < 3; i++)
    out[i] = hue[i];
  if (op == 0x3b)
    set_sat(out, sat(y));
  else if (op == 0x3c)
    set_sat(out, sat(x));
  set_lum(out, a, lum(l));
}

static uint32_t from_float(float a, float r, float g, float b) {
  float c[4] = {a, r, g, b};
  uint32_t v = 0;
  for (int i = 0; i < 4; i++) {
    float f = c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i];
    v = v << 8 | (uint32_t)(f * 255.0f + 0.5f);
  }
  return v;
}

/* one pixel of the operators computed in floating point, m the mask of each
 * channel. The hue etc. modes have no meaning with component alpha: ca set
 * leaves the destination as it is. */
static uint32_t combine_float(int op, uint32_t s, uint32_t m, uint32_t d, int ca) {
  if (ca && op >= 0x3b)
    return d;
  float sc[4], sa[4], dc[4], o[4];
  for (int i = 0; i < 4; i++) {   /* order a r g b */
    int sh = 24 - 8 * i;
    float mf = (float)(m >> sh & 255) / 255.0f;
    sc[i] = (float)(s >> sh & 255) / 255.0f * mf;
    sa[i] = (float)(s >> 24) / 255.0f * mf;
    dc[i] = (float)(d >> sh & 255) / 255.0f;
  }
  if (op < 0x30) {
    for (int i = 0; i < 4; i++) {
      float fa, fb;
      dc_factors(op, sa[i], dc[0], &fa, &fb);
      o[i] = minf(1, sc[i] * fa + dc[i] * fb);
    }
  } else {
    o[0] = sa[0] + dc[0] - sa[0] * dc[0];
    if (op >= 0x3b) {
      blend_hsl(op, sc + 1, sa[0], dc + 1, dc[0], o + 1);
      for (int i = 1; i < 4; i++)
        o[i] += sc[i] * (1 - dc[0]) + dc[i] * (1 - sa[0]);
    } else {
      for (int i = 1; i < 4; i++)
        o[i] = sc[i] * (1 - dc[0]) + dc[i] * (1 - sa[i]) + blend1(op, sc[i], sa[i], dc[i], dc[0]);
    }
  }
  return from_float(o[0], o[1], o[2], o[3]);
}

/* d = s op d, the mask already applied to s */
static void combine_u(int op, uint32_t *d, const uint32_t *s, int n) {
  switch (op) {
  case 0: memset(d, 0, (size_t)n * 4); return;
  case 1: memcpy(d, s, (size_t)n * 4); return;
  case 2: return;
  case 3: over_n(d, s, n); return;
  case 12:
    for (int i = 0; i < n; i++)
      d[i] = add4(d[i], s[i]);
    return;
  case 13:
    for (int i = 0; i < n; i++) {
      uint32_t x = s[i], sa = x >> 24, da = 255 - (d[i] >> 24);
      if (sa > da)
        x = mul4(x, (da * 255 + sa / 2) / sa);
      d[i] = add4(d[i], x);
    }
    return;
  }
  if (op > 13) {
    for (int i = 0; i < n; i++)
      d[i] = combine_float(op, s[i], 0xffffffffu, d[i], 0);
    return;
  }
  int fs = pd[op][0], fd = pd[op][1];
  for (int i = 0; i < n; i++) {
    uint32_t x = s[i], y = d[i], sa = x >> 24, da = y >> 24;
    uint32_t a = fs == F0 ? 0 : fs == F1 ? 255 : fs == FA ? da : 255 - da;
    uint32_t b = fd == F0 ? 0 : fd == F1 ? 255 : fd == FA ? sa : 255 - sa;
    d[i] = add4(mul4(x, a), mul4(y, b));
  }
}

/* component alpha: m has an alpha per channel */
static void combine_ca(int op, uint32_t *d, const uint32_t *s, const uint32_t *m, int n) {
  for (int i = 0; i < n; i++) {
    uint32_t x = mulc(s[i], m[i]), sa = mul4(m[i], s[i] >> 24), y = d[i];
    if (op == 13) {
      uint32_t r = 0, da = 255 - (y >> 24);
      for (int k = 0; k < 32; k += 8) {
        uint32_t c = x >> k & 255, a = sa >> k & 255;
        if (a > da)
          c = mul1(c, (da * 255 + a / 2) / a);
        c += y >> k & 255;
        r |= (c > 255 ? 255 : c) << k;
      }
      d[i] = r;
    } else if (op > 13) {
      d[i] = combine_float(op, s[i], m[i], y, 1);
    } else {
      int fs = pd[op][0], fd = pd[op][1];
      uint32_t da = y >> 24;
      uint32_t a = fs == F0 ? 0 : fs == F1 ? x : mul4(x, fs == FA ? da : 255 - da);
      uint32_t b = fd == F0 ? 0 : fd == F1 ? y : mulc(y, fd == FA ? sa : ~sa);
      d[i] = add4(a, b);
    }
  }
}

/* ---- reading pictures ---- */

typedef struct fetch {
  bx_picture *p;
  int mode;             /* 0 solid, 1 plain copy, 2 transformed image, 3 gradient */
  uint32_t solid;
  int fmt, opaque;
  const uint32_t *px;
  int stride, w, h;     /* the drawable */
  int x1, y1, x2, y2;   /* the part of it that has pixels */
  int ox, oy;           /* mode 1 */
  int affine;
} fetch;

static inline uint32_t to_argb(int fmt, uint32_t v) {
  switch (fmt) {
  case BX_ARGB32: return v;
  case BX_A8: return v << 24;
  case BX_A4: return (v & 15) * 0x11000000u;
  case BX_A1: return v & 1 ? 0xff000000u : 0;
  default: return v | 0xff000000u;
  }
}

static void fetch_init(fetch *f, bx_picture *p) {
  memset(f, 0, sizeof *f);
  f->p = p;
  f->fmt = p->fmt;
  if (p->kind == BX_PIC_SOLID) {
    f->solid = p->solid;
    f->opaque = p->solid >> 24 == 255;
    return;
  }
  const int32_t *t = p->t;
  f->affine = !p->has_transform || (t[6] == 0 && t[7] == 0 && t[8] == ONE);
  if (p->kind != BX_PIC_DRAWABLE) {
    f->mode = 3;
    return;
  }
  bx_drawable *d = p->d;
  f->w = f->x2 = d->width;
  f->h = f->y2 = d->height;
  if (d->is_window) {
    bx_window *top = __bx_toplevel((bx_window *)d);
    if (top && top->host && top->host->px && __bx_viewable((bx_window *)d)) {
      int ox, oy;
      bx_host *h = top->host;
      __bx_host_offset((bx_window *)d, &ox, &oy);
      f->stride = h->pw;
      f->px = h->px + (ptrdiff_t)oy * h->pw + ox;
      if (f->x1 < -ox)
        f->x1 = -ox;
      if (f->y1 < -oy)
        f->y1 = -oy;
      if (f->x2 > h->pw - ox)
        f->x2 = h->pw - ox;
      if (f->y2 > h->ph - oy)
        f->y2 = h->ph - oy;
    }
  } else {
    f->px = ((bx_pixmap *)d)->px;
    f->stride = d->width;
  }
  if (!f->px || f->x1 >= f->x2 || f->y1 >= f->y2) {
    f->px = NULL;
    f->mode = 0;
    f->solid = 0;
    return;
  }
  f->mode = 2;
  int shift_only = !p->has_transform || (f->affine && t[0] == ONE && t[4] == ONE && t[1] == 0 && t[3] == 0);
  if (shift_only && p->filter != BX_FILTER_CONVOLUTION) {
    int tx = p->has_transform ? t[2] : 0, ty = p->has_transform ? t[5] : 0;
    if (p->filter == BX_FILTER_NEAREST) {
      f->mode = 1;
      f->ox = (int)(((int64_t)tx + ONE / 2 - 1) >> 16);
      f->oy = (int)(((int64_t)ty + ONE / 2 - 1) >> 16);
    } else if (!(tx & 0xffff) && !(ty & 0xffff)) {
      f->mode = 1;
      f->ox = tx >> 16;
      f->oy = ty >> 16;
    }
  }
  f->opaque = !__bx_formats[p->fmt].alpha && p->repeat != BX_REPEAT_NONE;
  if (f->w == 1 && f->h == 1 && p->repeat != BX_REPEAT_NONE && f->mode == 1) {
    /* the usual way to make a solid colour before CreateSolidFill */
    f->mode = 0;
    f->solid = to_argb(f->fmt, f->px[0]);
    f->opaque = f->solid >> 24 == 255;
  }
}

static inline int wrap(int64_t v, int n, int repeat) {   /* -1: outside */
  if (v >= 0 && v < n)
    return (int)v;
  switch (repeat) {
  case BX_REPEAT_NORMAL:
    v %= n;
    return (int)(v < 0 ? v + n : v);
  case BX_REPEAT_PAD: return v < 0 ? 0 : n - 1;
  case BX_REPEAT_REFLECT:
    v %= 2 * (int64_t)n;
    if (v < 0)
      v += 2 * (int64_t)n;
    return (int)(v < n ? v : 2 * (int64_t)n - 1 - v);
  }
  return -1;
}

static inline uint32_t pixel_at(const fetch *f, int64_t x, int64_t y) {
  int ix = wrap(x, f->w, f->p->repeat), iy = wrap(y, f->h, f->p->repeat);
  if (ix < f->x1 || iy < f->y1 || ix >= f->x2 || iy >= f->y2)   /* also -1 */
    return 0;
  return to_argb(f->fmt, f->px[(ptrdiff_t)iy * f->stride + ix]);
}

static void plain_run(const fetch *f, const uint32_t *s, int n, uint32_t *out) {
  switch (f->fmt) {
  case BX_ARGB32: memcpy(out, s, (size_t)n * 4); break;
  case BX_XRGB24:
  case BX_XRGB32:
    for (int i = 0; i < n; i++)
      out[i] = s[i] | 0xff000000u;
    break;
  case BX_A8:
    for (int i = 0; i < n; i++)
      out[i] = s[i] << 24;
    break;
  default:
    for (int i = 0; i < n; i++)
      out[i] = to_argb(f->fmt, s[i]);
  }
}

static void fetch_plain(const fetch *f, int64_t x, int64_t y, int n, uint32_t *out) {
  x += f->ox;
  y += f->oy;
  int rep = f->p->repeat;
  if (rep == BX_REPEAT_NONE) {
    if (y < f->y1 || y >= f->y2 || x >= f->x2 || x + n <= f->x1) {
      memset(out, 0, (size_t)n * 4);
      return;
    }
    int a = x < f->x1 ? (int)(f->x1 - x) : 0, b = x + n > f->x2 ? (int)(f->x2 - x) : n;
    if (a)
      memset(out, 0, (size_t)a * 4);
    plain_run(f, f->px + (ptrdiff_t)y * f->stride + x + a, b - a, out + a);
    if (b < n)
      memset(out + b, 0, (size_t)(n - b) * 4);
    return;
  }
  int iy = wrap(y, f->h, rep);
  if (rep == BX_REPEAT_NORMAL && f->x1 == 0 && f->x2 == f->w && iy >= f->y1 && iy < f->y2) {
    const uint32_t *row = f->px + (ptrdiff_t)iy * f->stride;
    int ix = wrap(x, f->w, rep);
    while (n > 0) {
      int k = f->w - ix < n ? f->w - ix : n;
      plain_run(f, row + ix, k, out);
      out += k;
      n -= k;
      ix = 0;
    }
    return;
  }
  for (int i = 0; i < n; i++)
    out[i] = pixel_at(f, x + i, iy);
}

static uint32_t bilinear(const fetch *f, int64_t x, int64_t y) {
  x -= ONE / 2;
  y -= ONE / 2;
  uint32_t fx = (uint32_t)(x >> 9 & 127) * 2, fy = (uint32_t)(y >> 9 & 127) * 2;
  int64_t ix = x >> 16, iy = y >> 16;
  uint32_t a, b, c, d;
  if (ix >= f->x1 && iy >= f->y1 && ix + 1 < f->x2 && iy + 1 < f->y2) {
    const uint32_t *p = f->px + (ptrdiff_t)iy * f->stride + ix;
    a = to_argb(f->fmt, p[0]);
    b = to_argb(f->fmt, p[1]);
    c = to_argb(f->fmt, p[f->stride]);
    d = to_argb(f->fmt, p[f->stride + 1]);
  } else {
    a = pixel_at(f, ix, iy);
    b = pixel_at(f, ix + 1, iy);
    c = pixel_at(f, ix, iy + 1);
    d = pixel_at(f, ix + 1, iy + 1);
  }
  uint32_t wd = fx * fy, wc = (fy << 8) - wd, wb = (fx << 8) - wd, wa = 65536 - (fx << 8) - (fy << 8) + wd;
  uint32_t r = 0;
  for (int k = 0; k < 32; k += 8)
    r |= (((a >> k & 255) * wa + (b >> k & 255) * wb + (c >> k & 255) * wc + (d >> k & 255) * wd) >> 16) << k;
  return r;
}

static uint32_t convolve(const fetch *f, int64_t x, int64_t y) {
  const bx_picture *p = f->p;
  int64_t x0 = (x - 1 - ((p->cw * ONE - ONE) >> 1)) >> 16, y0 = (y - 1 - ((p->ch * ONE - ONE) >> 1)) >> 16;
  int64_t s[4] = {0, 0, 0, 0};
  for (int j = 0; j < p->ch; j++)
    for (int i = 0; i < p->cw; i++) {
      int64_t k = p->kernel[j * p->cw + i];
      if (!k)
        continue;
      uint32_t v = pixel_at(f, x0 + i, y0 + j);
      for (int c = 0; c < 4; c++)
        s[c] += k * (int64_t)(v >> (8 * c) & 255);
    }
  uint32_t r = 0;
  for (int c = 0; c < 4; c++) {
    int64_t v = (s[c] + ONE / 2) >> 16;
    r |= (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v) << (8 * c);
  }
  return r;
}

/* the picture position of the centre of destination pixel (x, y) and its
 * step per pixel, 16.16 homogeneous */
static void transform_start(const bx_picture *p, int x, int y, int64_t v[3], int64_t u[3]) {
  int64_t cx = (int64_t)x * ONE + ONE / 2, cy = (int64_t)y * ONE + ONE / 2;
  if (!p->has_transform) {
    v[0] = cx;
    v[1] = cy;
    v[2] = ONE;
    u[0] = ONE;
    u[1] = u[2] = 0;
    return;
  }
  for (int i = 0; i < 3; i++) {
    v[i] = (p->t[3 * i] * cx + p->t[3 * i + 1] * cy + (int64_t)p->t[3 * i + 2] * ONE + ONE / 2) >> 16;
    u[i] = p->t[3 * i];
  }
}

static void fetch_transformed(const fetch *f, int x, int y, int n, uint32_t *out) {
  const bx_picture *p = f->p;
  int64_t v[3], u[3];
  transform_start(p, x, y, v, u);
  for (int i = 0; i < n; i++) {
    int64_t px = v[0], py = v[1];
    if (!f->affine) {
      if (v[2] == 0) {
        out[i] = 0;
        for (int k = 0; k < 3; k++)
          v[k] += u[k];
        continue;
      }
      px = (int64_t)floor((double)v[0] * ONE / (double)v[2]);
      py = (int64_t)floor((double)v[1] * ONE / (double)v[2]);
    }
    if (p->filter == BX_FILTER_BILINEAR)
      out[i] = bilinear(f, px, py);
    else if (p->filter == BX_FILTER_CONVOLUTION)
      out[i] = convolve(f, px, py);
    else
      out[i] = pixel_at(f, (px - 1) >> 16, (py - 1) >> 16);
    v[0] += u[0];
    v[1] += u[1];
    v[2] += u[2];
  }
}

/* ---- gradients ---- */

/* the last segment between two stops that was used */
typedef struct segment {
  int64_t x1, x2;       /* 16.16; empty at first */
  float c[4], k[4];     /* the colour at x1 and its slope */
} segment;

static inline int64_t to_fixed(double t) {   /* rounded; far values are clamped */
  t = t * ONE + 0.5;
  if (!(t > -1e15))
    return (int64_t)-1000000000000000;
  if (t > 1e15)
    return (int64_t)1000000000000000;
  int64_t i = (int64_t)t;
  return i - (t < (double)i);
}

/* the colour at position pos (any value; the repeat mode applies), which
 * has the precision of the stops */
static uint32_t gradient_color(const bx_picture *p, segment *g, double pos) {
  int64_t t = to_fixed(pos);
  const bx_stop *s = p->stops;
  int n = p->nstops;
  switch (p->repeat) {
  case BX_REPEAT_NONE:
    if (t < (int64_t)(s[0].x * ONE) || t >= (int64_t)(s[n - 1].x * ONE))
      return 0;
    break;
  case BX_REPEAT_NORMAL: t &= ONE - 1; break;
  case BX_REPEAT_REFLECT:
    t = (t < 0 ? -t : t) & (2 * ONE - 1);
    if (t > ONE)
      t = 2 * ONE - t;
    break;
  }
  if (t < g->x1 || t >= g->x2) {
    int k = 0;
    while (k < n && t >= (int64_t)(s[k].x * ONE))
      k++;
    const bx_stop *l = &s[k - 1], *r = &s[k];   /* sentinels at both ends */
    g->x1 = (int64_t)(l->x * ONE);
    g->x2 = (int64_t)(r->x * ONE);
    float w = g->x2 > g->x1 ? 1.0f / (float)(g->x2 - g->x1) : 0;
    for (int i = 0; i < 4; i++) {
      g->c[i] = l->c[i];
      g->k[i] = (r->c[i] - l->c[i]) * w;
    }
  }
  float f = (float)(t - g->x1);
  float al = g->c[0] + g->k[0] * f, m = al * 255.0f;   /* within 0..1: no clamping needed */
  uint32_t v = (uint32_t)(int)(m + 0.5f);
  for (int i = 1; i < 4; i++)
    v = v << 8 | (uint32_t)(int)(m * (g->c[i] + g->k[i] * f) + 0.5f);
  return v;
}

static void fetch_gradient(const fetch *f, int x, int y, int n, uint32_t *out) {
  const bx_picture *p = f->p;
  int64_t v[3], u[3];
  transform_start(p, x, y, v, u);
  const double *g = p->g;
  segment seg = {0, 0, {0}, {0}};
  double lx = 0, ly = 0, ll = 0, dr = 0, a = 0;
  if (p->kind == BX_PIC_LINEAR) {
    lx = g[2] - g[0];
    ly = g[3] - g[1];
    ll = lx * lx + ly * ly;
  } else if (p->kind == BX_PIC_RADIAL) {
    lx = g[3] - g[0];
    ly = g[4] - g[1];
    dr = g[5] - g[2];
    a = lx * lx + ly * ly - dr * dr;
  }
  for (int i = 0; i < n; i++) {
    double px = (double)(v[0] + i * u[0]), py = (double)(v[1] + i * u[1]), w = (double)(v[2] + i * u[2]);
    if (w == 0) {
      out[i] = 0;
      continue;
    }
    px /= w;
    py /= w;
    double t = 0;
    int ok = 1;
    if (p->kind == BX_PIC_LINEAR) {
      t = ll > 0 ? ((px - g[0]) * lx + (py - g[1]) * ly) / ll : 0;
    } else if (p->kind == BX_PIC_CONICAL) {
      t = atan2(py - g[1], px - g[0]) / 6.283185307179586 + g[2] / 360.0;
      t = 1 - (t - floor(t));
    } else {
      /* the largest t whose circle passes through the point and has a
       * radius that is not negative */
      double qx = px - g[0], qy = py - g[1];
      double b = qx * lx + qy * ly + g[2] * dr, c = qx * qx + qy * qy - g[2] * g[2];
      double r[2];
      int nr = 0;
      if (a == 0) {
        if (b != 0)
          r[nr++] = c / (2 * b);
      } else {
        double disc = b * b - a * c;
        if (disc >= 0) {
          double q = sqrt(disc), r1 = (b + q) / a, r2 = (b - q) / a;
          r[nr++] = r1 > r2 ? r1 : r2;
          r[nr++] = r1 > r2 ? r2 : r1;
        }
      }
      ok = 0;
      for (int k = 0; k < nr && !ok; k++)
        if (p->repeat == BX_REPEAT_NONE ? r[k] >= 0 && r[k] <= 1 : g[2] + r[k] * dr >= 0) {
          t = r[k];
          ok = 1;
        }
    }
    out[i] = ok ? gradient_color(p, &seg, t) : 0;
  }
}

static void fetch_row(const fetch *f, int x, int y, int n, uint32_t *out) {
  switch (f->mode) {
  case 0:
    for (int i = 0; i < n; i++)
      out[i] = f->solid;
    break;
  case 1: fetch_plain(f, x, y, n, out); break;
  case 2: fetch_transformed(f, x, y, n, out); break;
  default: fetch_gradient(f, x, y, n, out);
  }
}

void __bx_picture_read(bx_picture *p, int x, int y, int n, uint32_t *out) {
  fetch f;
  fetch_init(&f, p);
  fetch_row(&f, x, y, n, out);
}

/* ---- compositing ---- */

static void store_row(int fmt, uint32_t *px, const uint32_t *v, int n) {
  switch (fmt) {
  case BX_ARGB32: memcpy(px, v, (size_t)n * 4); break;
  case BX_A8:
    for (int i = 0; i < n; i++)
      px[i] = v[i] >> 24;
    break;
  case BX_A4:
    for (int i = 0; i < n; i++)
      px[i] = v[i] >> 28;
    break;
  case BX_A1:
    for (int i = 0; i < n; i++)
      px[i] = v[i] >> 31;
    break;
  default:
    for (int i = 0; i < n; i++)
      px[i] = v[i] & 0xffffff;
  }
}

/* solid colour over the destination through an 8-bit mask: text */
static void solid_mask_over(uint32_t *d, uint32_t s, const uint8_t *m, int n, uint32_t keep) {
  uint32_t sa = s >> 24;
  for (int i = 0; i < n; i++) {
    uint32_t a = m[i];
    if (!a)
      continue;
    if (a == 255 && sa == 255) {
      d[i] = s & keep;
      continue;
    }
    uint32_t x = a == 255 ? s : mul4(s, a);
    d[i] = add4(x, mul4(d[i], 255 - (x >> 24))) & keep;
  }
}

void __bx_composite(int op, bx_picture *src, int sx, int sy, bx_picture *mask, int mx, int my, const bx_mask *m,
                    bx_target *t, int dstfmt, const bx_rect *rect) {
  if (!t->px)
    return;
  fetch fs, fm;
  fetch_init(&fs, src);
  if (mask)
    fetch_init(&fm, mask);
  int ca = mask && mask->component_alpha && (mask->kind != BX_PIC_DRAWABLE || __bx_formats[mask->fmt].rgb);
  int in32 = dstfmt <= BX_XRGB32;
  uint32_t keep = dstfmt == BX_ARGB32 ? 0xffffffffu : 0xffffff;
  if (mask && !ca && fm.mode == 0 && fm.solid >> 24 == 255)
    mask = NULL;
  if (op == 3 && fs.opaque && !mask && !m)
    op = 1;
  /* destination alpha is not needed: combine in place */
  int inplace = in32 && (dstfmt == BX_ARGB32 || op == 1 || op == 3 || op == 12);
  uint32_t sbuf[CHUNK], mbuf[CHUNK], dbuf[CHUNK];
  for (int i = 0; i < t->clip.n; i++) {
    bx_rect r = t->clip.r[i];
    if (r.x1 < rect->x1)
      r.x1 = rect->x1;
    if (r.y1 < rect->y1)
      r.y1 = rect->y1;
    if (r.x2 > rect->x2)
      r.x2 = rect->x2;
    if (r.y2 > rect->y2)
      r.y2 = rect->y2;
    if (r.x1 >= r.x2 || r.y1 >= r.y2)
      continue;
    __bx_target_bbox(t, r.x1, r.y1, r.x2, r.y2);
    /* bottom-up when the source is the same surface further up */
    int up = fs.mode == 1 && fs.px && sy + fs.oy < 0 && fs.px == t->px;
    for (int k = 0; k < r.y2 - r.y1; k++) {
      int y = up ? r.y2 - 1 - k : r.y1 + k;
      uint32_t *row = t->px + (ptrdiff_t)y * t->stride;
      if (m && m->a && op == 3 && fs.mode == 0 && in32 && dstfmt != BX_XRGB32) {
        solid_mask_over(row + r.x1, fs.solid, m->a + (size_t)(y - m->y) * m->w + (r.x1 - m->x), r.x2 - r.x1, keep);
        continue;
      }
      if (fs.mode == 0)
        fetch_row(&fs, 0, 0, r.x2 - r.x1 < CHUNK ? r.x2 - r.x1 : CHUNK, sbuf);
      int dirty = 0;   /* sbuf no longer holds the solid colour */
      for (int x = r.x1; x < r.x2; x += CHUNK) {
        int n = r.x2 - x < CHUNK ? r.x2 - x : CHUNK;
        if (fs.mode != 0 || dirty)
          fetch_row(&fs, x + sx, y + sy, n, sbuf);
        const uint32_t *cam = NULL;
        if (op > 13 && !ca && (mask || (m && m->a))) {
          /* these work on unrounded products */
          if (mask)
            fetch_row(&fm, x + mx, y + my, n, mbuf);
          uint32_t *d = row + x;
          const uint8_t *a = mask ? NULL : m->a + (size_t)(y - m->y) * m->w + (x - m->x);
          for (int j = 0; j < n; j++)
            dbuf[j] = combine_float(op, sbuf[j], (a ? a[j] : mbuf[j] >> 24) * 0x01010101u, to_argb(dstfmt, d[j]), 0);
          store_row(dstfmt, d, dbuf, n);
          continue;
        }
        if (mask) {
          fetch_row(&fm, x + mx, y + my, n, mbuf);
          if (ca)
            cam = mbuf;
          else
            for (int j = 0; j < n; j++)
              sbuf[j] = mul4(sbuf[j], mbuf[j] >> 24);
          dirty = !ca;
        } else if (m && m->ca) {
          cam = m->ca + (size_t)(y - m->y) * m->w + (x - m->x);
        } else if (m) {
          const uint8_t *a = m->a + (size_t)(y - m->y) * m->w + (x - m->x);
          for (int j = 0; j < n; j++)
            sbuf[j] = mul4(sbuf[j], a[j]);
          dirty = 1;
        }
        uint32_t *d = row + x;
        if (inplace) {
          if (cam)
            combine_ca(op, d, sbuf, cam, n);
          else
            combine_u(op, d, sbuf, n);
          if (keep != 0xffffffffu)
            for (int j = 0; j < n; j++)
              d[j] &= keep;
          continue;
        }
        for (int j = 0; j < n; j++)
          dbuf[j] = to_argb(dstfmt, d[j]);
        if (cam)
          combine_ca(op, dbuf, sbuf, cam, n);
        else
          combine_u(op, dbuf, sbuf, n);
        store_row(dstfmt, d, dbuf, n);
      }
    }
  }
}

/* ---- trapezoids ----
 *
 * A pixel is sampled on a grid: 17 columns by 15 rows for an 8-bit mask, 5
 * by 3 for a 4-bit one, its centre for a 1-bit one; the coverage is the
 * number of samples between the edges, which is the full mask value when
 * all are. Columns and rows are equally spaced, half a step from the pixel's
 * borders at both ends. */

static int64_t clamp32(double v) { return v < -2147483648.0 ? INT32_MIN : v > 2147483647.0 ? INT32_MAX : (int64_t)v; }

/* the line's x at y, rounded down (exact values to the left) */
int32_t __bx_line_x(const bx_line *l, int32_t y) {
  int64_t x1 = l->x1, y1 = l->y1, x2 = l->x2, y2 = l->y2;
  if (y1 > y2) {
    int64_t t = y1;
    y1 = y2;
    y2 = t;
    t = x1;
    x1 = x2;
    x2 = t;
  }
  int64_t dy = y2 - y1, dx = x2 - x1, n = y - y1;
  if (dy == 0)
    return (int32_t)x1;
  int neg = (dx < 0) != (n < 0);
  uint64_t adx = (uint64_t)(dx < 0 ? -dx : dx), an = (uint64_t)(n < 0 ? -n : n), udy = (uint64_t)dy;
  uint64_t q = adx / udy, rem = adx % udy;
  double whole = (double)q * (double)an;
  if (whole > 4e9)
    return (int32_t)clamp32(neg ? (double)x1 - whole : (double)x1 + whole);
  uint64_t frac = an * rem;
  int64_t v = (int64_t)(q * an);
  if (neg)
    v = -(v + (int64_t)((frac + udy - 1) / udy));
  else
    v += frac ? (int64_t)((frac - 1) / udy) : 0;
  v += x1;
  return (int32_t)(v < INT32_MIN ? INT32_MIN : v > INT32_MAX ? INT32_MAX : v);
}

void __bx_mask_trap(bx_mask *m, int bits, int32_t top, int32_t bottom, const bx_line *l, const bx_line *r) {
  int ny = bits == 8 ? 15 : bits == 4 ? 3 : 1, nx = bits == 8 ? 17 : bits == 4 ? 5 : 1;
  int unit = bits == 8 ? 1 : bits == 4 ? 17 : 255;
  int32_t ystep = ONE / ny, yfirst = (ONE - (ny - 1) * ystep) / 2;
  int32_t xstep = ONE / nx, xfirst = (ONE - (nx - 1) * xstep) / 2;
  int64_t py0 = top >> 16, py1 = ((int64_t)bottom + ONE - 1) >> 16;
  if (py0 < m->y)
    py0 = m->y;
  if (py1 > m->y + m->h)
    py1 = m->y + m->h;
  int64_t left = (int64_t)m->x * ONE, right = ((int64_t)m->x + m->w) * ONE;
  int *cover = malloc(sizeof(int) * 2 * ((size_t)m->w + 2));
  if (!cover)
    return;
  int *step = cover + m->w + 2;   /* change of the count of full pixels */
  for (int64_t py = py0; py < py1; py++) {
    int lo = m->w, hi = 0;
    memset(cover, 0, sizeof(int) * 2 * ((size_t)m->w + 2));
    for (int k = 0; k < ny; k++) {
      int64_t y = py * ONE + yfirst + (int64_t)k * ystep;
      if (y < top || y >= bottom)
        continue;
      int64_t lx = __bx_line_x(l, (int32_t)y), rx = __bx_line_x(r, (int32_t)y);
      if (bits == 1) {   /* the pixel centres in [lx, rx) */
        lx = (lx + ONE / 2 - 1) >> 16 << 16;
        rx = (rx + ONE / 2 - 1) >> 16 << 16;
      }
      if (lx < left)
        lx = left;
      if (rx > right)
        rx = right;
      if (rx <= lx)
        continue;
      lx -= left;
      rx -= left;
      int a = (int)(lx >> 16), b = (int)(rx >> 16);
      int na = bits == 1 ? 0 : ((int)(lx & 0xffff) + xfirst) / xstep, nb = bits == 1 ? 0 : ((int)(rx & 0xffff) + xfirst) / xstep;
      if (a < lo)
        lo = a;
      if (b + 1 > hi)
        hi = b + 1;
      if (a == b) {
        cover[a] += nb - na;
      } else {
        cover[a] += nx - na;
        step[a + 1] += nx;
        step[b] -= nx;
        cover[b] += nb;
      }
    }
    if (hi > m->w)
      hi = m->w;
    uint8_t *row = m->a + (size_t)(py - m->y) * m->w;
    int full = 0;
    for (int x = lo; x < hi; x++) {
      full += step[x];
      int v = row[x] + (full + cover[x]) * unit;
      row[x] = (uint8_t)(v > 255 ? 255 : v);
    }
  }
  free(cover);
}
